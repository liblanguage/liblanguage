#include "core/regex.h"
#include "core/util.h"
#include "core/utf8.h"
#include "utf8proc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

/* Fast matcher for simple full-match patterns (ASCII literals, ., character
 * classes, top-level alternation, fixed patterns and a leading/trailing .*).
 * Anything outside that subset, and non-ASCII subjects, fall back to PCRE2. */
typedef enum { FA_LIT, FA_ANY, FA_CLASS } fast_atom_kind;
typedef enum { FA_MODE_LITERAL_ALT, FA_MODE_FIXED, FA_MODE_PREFIX_STAR, FA_MODE_SUFFIX_STAR,
               FA_MODE_ALT_MIXED, FA_MODE_LITERAL_SET } fast_mode;
typedef enum { FB_FIXED = 0, FB_PREFIX_STAR = 1, FB_SUFFIX_STAR = 2 } fast_branch_kind;
typedef struct ll_fast_atom {
    uint8_t kind;
    uint8_t ch;
    uint64_t bits[2];
} ll_fast_atom;
typedef struct ll_fast_re {
    int caseless;
    fast_mode mode;
    char *literals;
    uint32_t *lit_off;
    uint32_t *lit_len;
    uint64_t *lit_hashes;
    size_t *lit_hash;
    size_t lit_hash_cap;
    size_t lit_data_len, lit_data_cap;
    size_t n_lits, cap_lits;
    ll_fast_atom *atoms;
    size_t n_atoms, cap_atoms;
    uint32_t *br_off;
    uint32_t *br_len;
    uint8_t *br_kind;
    size_t n_branches, cap_branches;
} ll_fast_re;

static void ll_fast_re_free(void *p) {
    ll_fast_re *fr = (ll_fast_re *)p;
    if (!fr) return;
    free(fr->literals);
    free(fr->lit_off);
    free(fr->lit_len);
    free(fr->lit_hashes);
    free(fr->lit_hash);
    free(fr->atoms);
    free(fr->br_off);
    free(fr->br_len);
    free(fr->br_kind);
    free(fr);
}

static int fast_class_bit(const uint64_t bits[2], unsigned char c) {
    return (int)((bits[c >> 6] >> (c & 63)) & 1u);
}
static void fast_class_set(uint64_t bits[2], unsigned char c) {
    bits[c >> 6] |= (uint64_t)1u << (c & 63);
}

/* Parses a fixed sequence of atoms (no quantifiers/alternation/groups).
 * Returns 0 on success, -1 if outside the fast subset. */
static int fast_parse_fixed(const char *pat, size_t len, int caseless, ll_fast_atom **out,
                            size_t *out_n, int *all_literal) {
    ll_fast_atom *atoms = NULL;
    size_t n = 0, cap = 0;
    int all_lit = 1;
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)pat[i];
        ll_fast_atom a;
        memset(&a, 0, sizeof(a));
        if (c == '.') {
            a.kind = FA_ANY;
            all_lit = 0;
            i++;
        } else if (c == '[') {
            size_t j = i + 1;
            int neg = 0;
            if (j < len && pat[j] == '^') {
                neg = 1;
                j++;
            }
            if (j >= len || pat[j] == ']') goto fail;
            uint64_t bits[2] = {0, 0};
            size_t class_start = j;
            while (j < len && pat[j] != ']') {
                unsigned char ch = (unsigned char)pat[j];
                if (ch >= 0x80 || ch == '\\' || ch == '[' || ch == '&' ||
                    ch == '^' || ch == '$' || ch < 0x20)
                    goto fail;
                if (j + 2 < len && pat[j + 1] == '-' && pat[j + 2] != ']') {
                    unsigned char end = (unsigned char)pat[j + 2];
                    if (end >= 0x80 || end < ch || end == '\\' || end == '[' ||
                        end == '&' || end == '^' || end == '$' || end < 0x20)
                        goto fail;
                    for (unsigned int k = ch; k <= end; k++) fast_class_set(bits, (unsigned char)k);
                    j += 3;
                    continue;
                }
                if (ch == '-' && j != class_start && (j + 1 >= len || pat[j + 1] != ']'))
                    goto fail;
                fast_class_set(bits, ch);
                j++;
            }
            if (j >= len || pat[j] != ']') goto fail;
            if (caseless) {
                for (unsigned char k = 'a'; k <= 'z'; k++)
                    if (fast_class_bit(bits, k)) fast_class_set(bits, (unsigned char)(k - 32));
                for (unsigned char k = 'A'; k <= 'Z'; k++)
                    if (fast_class_bit(bits, k)) fast_class_set(bits, (unsigned char)(k + 32));
            }
            if (neg) {
                bits[0] = ~bits[0];
                bits[1] = ~bits[1];
            }
            a.kind = FA_CLASS;
            memcpy(a.bits, bits, sizeof(bits));
            all_lit = 0;
            i = j + 1;
        } else if (c >= 0x20 && c < 0x7f && !strchr("\\(){}^$|*+?[]", (char)c)) {
            a.kind = FA_LIT;
            if (caseless && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
            a.ch = c;
            i++;
        } else {
            goto fail;
        }
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 8;
            ll_fast_atom *na = (ll_fast_atom *)realloc(atoms, nc * sizeof(*na));
            if (!na) goto fail;
            atoms = na;
            cap = nc;
        }
        atoms[n++] = a;
    }
    *out = atoms;
    *out_n = n;
    if (all_literal) *all_literal = all_lit;
    return 0;
fail:
    free(atoms);
    return -1;
}

static int fast_add_atoms(ll_fast_re *fr, const ll_fast_atom *atoms, size_t n) {
    if (n == 0) return 0;
    if (fr->n_atoms + n > fr->cap_atoms) {
        size_t nc = fr->cap_atoms ? fr->cap_atoms * 2 : 8;
        while (nc < fr->n_atoms + n) nc *= 2;
        ll_fast_atom *na = (ll_fast_atom *)realloc(fr->atoms, nc * sizeof(*na));
        if (!na) return -1;
        fr->atoms = na;
        fr->cap_atoms = nc;
    }
    memcpy(fr->atoms + fr->n_atoms, atoms, n * sizeof(*atoms));
    fr->n_atoms += n;
    return 0;
}

static int fast_add_branch(ll_fast_re *fr, uint32_t off, uint32_t len, uint8_t kind) {
    if (fr->n_branches == fr->cap_branches) {
        size_t nc = fr->cap_branches ? fr->cap_branches * 2 : 4;
        uint32_t *no = (uint32_t *)realloc(fr->br_off, nc * sizeof(uint32_t));
        if (!no) return -1;
        fr->br_off = no;
        uint32_t *nl = (uint32_t *)realloc(fr->br_len, nc * sizeof(uint32_t));
        if (!nl) return -1;
        fr->br_len = nl;
        uint8_t *nk = (uint8_t *)realloc(fr->br_kind, nc * sizeof(uint8_t));
        if (!nk) return -1;
        fr->br_kind = nk;
        fr->cap_branches = nc;
    }
    fr->br_off[fr->n_branches] = off;
    fr->br_len[fr->n_branches] = len;
    fr->br_kind[fr->n_branches] = kind;
    fr->n_branches++;
    return 0;
}

static int fast_add_literal(ll_fast_re *fr, const char *s, size_t n) {
    if (fr->n_lits == fr->cap_lits) {
        size_t nc = fr->cap_lits ? fr->cap_lits * 2 : 4;
        uint32_t *no = (uint32_t *)realloc(fr->lit_off, nc * sizeof(uint32_t));
        if (!no) return -1;
        fr->lit_off = no;
        uint32_t *nl = (uint32_t *)realloc(fr->lit_len, nc * sizeof(uint32_t));
        if (!nl) return -1;
        fr->lit_len = nl;
        fr->cap_lits = nc;
    }
    size_t old_len = fr->lit_data_len;
    size_t need = old_len + n + 1;
    if (need > fr->lit_data_cap) {
        size_t nc = fr->lit_data_cap ? fr->lit_data_cap : 64;
        while (nc < need) nc *= 2;
        char *nl = (char *)realloc(fr->literals, nc);
        if (!nl) return -1;
        fr->literals = nl;
        fr->lit_data_cap = nc;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (fr->caseless && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        fr->literals[old_len + i] = (char)c;
    }
    fr->literals[old_len + n] = '\0';
    fr->lit_data_len = old_len + n;
    fr->lit_off[fr->n_lits] = (uint32_t)old_len;
    fr->lit_len[fr->n_lits] = (uint32_t)n;
    fr->n_lits++;
    return 0;
}

static int fast_split_branches(const char *pat, size_t *starts, size_t *lens, size_t *out_n) {
    size_t n = 0, start = 0, i = 0, len = strlen(pat);
    int in_class = 0;
    for (; i < len; i++) {
        char c = pat[i];
        if (c == '\\') {
            if (i + 1 < len) i++;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = 0;
            continue;
        }
        if (c == '[') {
            in_class = 1;
            continue;
        }
        if (c == '|') {
            if (n >= 128) return -1;
            starts[n] = start;
            lens[n] = i - start;
            n++;
            start = i + 1;
        }
    }
    if (n >= 128) return -1;
    starts[n] = start;
    lens[n] = len - start;
    *out_n = n + 1;
    return 0;
}

/* Expands simple optional elements (X? or (...)?) into alternative branch
 * strings. Only handles the subset accepted by fast_parse_fixed; anything else
 * makes the fast compiler fall back to PCRE2. */
static int fast_expand_rec(const char *p, size_t len, char ***out, size_t *out_n, size_t *cap,
                           int depth) {
    if (depth > 8 || *out_n >= 32) return -1;
    size_t q = (size_t)-1;
    int in_class = 0;
    for (size_t i = 0; i < len; i++) {
        char c = p[i];
        if (c == '\\') return -1;
        if (in_class) {
            if (c == ']') in_class = 0;
            continue;
        }
        if (c == '[') {
            in_class = 1;
            continue;
        }
        if (c == '?') {
            if (i + 1 < len && p[i + 1] == '?') return -1;
            if (i == 0 || p[i - 1] == '(') return -1;
            q = i;
            break;
        }
    }
    if (q == (size_t)-1) {
        char *s = (char *)malloc(len + 1);
        if (!s) return -1;
        memcpy(s, p, len);
        s[len] = '\0';
        if (*out_n == *cap) {
            size_t nc = *cap ? *cap * 2 : 4;
            char **no = (char **)realloc(*out, nc * sizeof(char *));
            if (!no) {
                free(s);
                return -1;
            }
            *out = no;
            *cap = nc;
        }
        (*out)[(*out_n)++] = s;
        return 0;
    }
    size_t start = 0;
    int is_group = 0;
    if (p[q - 1] == ')') {
        int par = 0;
        size_t j = q;
        int found = 0;
        while (j > 0) {
            j--;
            if (p[j] == ')') par++;
            else if (p[j] == '(') {
                par--;
                if (par == 0) {
                    start = j;
                    found = 1;
                    break;
                }
            }
        }
        if (!found || (start + 1 < len && p[start + 1] == '?')) return -1;
        is_group = 1;
    } else if (p[q - 1] == ']') {
        size_t j = q - 1;
        int found = 0;
        while (j > 0) {
            j--;
            if (p[j] == '[') {
                start = j;
                found = 1;
                break;
            }
        }
        if (!found) return -1;
    } else {
        unsigned char c = (unsigned char)p[q - 1];
        if (c < 0x20 || c >= 0x7f || c == '(' || c == ')' || c == '|' || c == '*' ||
            c == '+' || c == '?')
            return -1;
        start = q - 1;
    }
    size_t elem_start = start, elem_end = q;
    if (is_group) {
        elem_start = start + 1;
        elem_end = q - 1;
    }
    /* Branch without the optional element. */
    size_t without_len = start + (len - (q + 1));
    char *without = (char *)malloc(without_len + 1);
    if (!without) return -1;
    if (start > 0) memcpy(without, p, start);
    if (len > q + 1) memcpy(without + start, p + q + 1, len - (q + 1));
    without[without_len] = '\0';
    int rc = fast_expand_rec(without, without_len, out, out_n, cap, depth + 1);
    free(without);
    if (rc != 0) return -1;
    /* Branch with the element included (group parentheses removed). */
    size_t elem_len = elem_end - elem_start;
    size_t with_len = start + elem_len + (len - (q + 1));
    char *with = (char *)malloc(with_len + 1);
    if (!with) return -1;
    if (start > 0) memcpy(with, p, start);
    if (elem_len > 0) memcpy(with + start, p + elem_start, elem_len);
    if (len > q + 1) memcpy(with + start + elem_len, p + q + 1, len - (q + 1));
    with[with_len] = '\0';
    rc = fast_expand_rec(with, with_len, out, out_n, cap, depth + 1);
    free(with);
    return rc;
}

static void fast_free_strings(char **items, size_t n) {
    if (!items) return;
    for (size_t i = 0; i < n; i++) free(items[i]);
    free(items);
}

static uint64_t fast_lit_hash(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* Builds a compact hash-set matcher for a pure literal alternation such as
 * "aérer|abaisser|...". Large LanguageTool regexes exceed PCRE2's 64 KiB
 * compiled-code limit, so this keeps them native and fast. Returns 0 on
 * success, -1 if the pattern uses anything outside literal alternation. */
static int fast_compile_literal_set(ll_fast_re *fr, const char *pat, int caseless) {
    const char *meta = "\\.^$?*+()[]{}";
    size_t nbranches = 1;
    for (size_t i = 0; pat[i];) {
        unsigned char c = (unsigned char)pat[i];
        if (c == '|') {
            nbranches++;
            i++;
            continue;
        }
        if (c < 0x20 || c == 0x7f || (c < 0x80 && strchr(meta, (char)c))) return -1;
        if (nbranches == 0) return -1;
        if (c < 0x80) i++;
        else {
            uint32_t cp = 0;
            size_t k = ll_utf8_decode(pat + i, &cp);
            if (k == 0) return -1;
            i += k;
        }
    }
    fr->caseless = 0;
    size_t start = 0;
    int empty_branch = (pat[0] == '\0');
    size_t plen = strlen(pat);
    for (size_t i = 0; i <= plen; i++) {
        int at_end = (i == plen);
        if (!at_end && pat[i] != '|') continue;
        size_t blen = i - start;
        if (blen == 0) {
            empty_branch = 1;
            break;
        }
        if (caseless) {
            char *tmp = (char *)malloc(blen + 1);
            if (!tmp) return -1;
            memcpy(tmp, pat + start, blen);
            tmp[blen] = '\0';
            char *folded = ll_utf8_tolower(tmp);
            free(tmp);
            if (!folded) return -1;
            int rc = fast_add_literal(fr, folded, strlen(folded));
            free(folded);
            if (rc != 0) return -1;
        } else if (fast_add_literal(fr, pat + start, blen) != 0) {
            return -1;
        }
        start = i + 1;
    }
    if (empty_branch || fr->n_lits == 0) return -1;
    fr->lit_hashes = (uint64_t *)calloc(fr->n_lits, sizeof(uint64_t));
    if (!fr->lit_hashes) return -1;
    size_t cap = 8;
    while (cap < fr->n_lits * 2) cap *= 2;
    fr->lit_hash = (size_t *)calloc(cap, sizeof(size_t));
    if (!fr->lit_hash) return -1;
    fr->lit_hash_cap = cap;
    for (size_t i = 0; i < fr->n_lits; i++) {
        uint64_t h = fast_lit_hash(fr->literals + fr->lit_off[i], fr->lit_len[i]);
        fr->lit_hashes[i] = h;
        size_t slot = (size_t)h & (cap - 1);
        while (fr->lit_hash[slot] != 0) slot = (slot + 1) & (cap - 1);
        fr->lit_hash[slot] = i + 1;
    }
    fr->mode = FA_MODE_LITERAL_SET;
    fr->caseless = caseless ? 1 : 0;
    (void)nbranches;
    return 0;
}

static char *fast_fold_subject(const char *s, char *stackbuf, size_t stackcap,
                               size_t *out_len) {
    size_t slen = strlen(s);
    char *buf = stackbuf;
    if (slen * 4 + 8 > stackcap) {
        buf = (char *)malloc(slen * 4 + 8);
        if (!buf) return NULL;
    }
    char *o = buf;
    const char *p = s;
    while (*p) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (cp < 0x80) {
            if (cp >= 'A' && cp <= 'Z') cp += 32;
            *o++ = (char)cp;
        } else {
            utf8proc_int32_t lc = utf8proc_tolower((utf8proc_int32_t)cp);
            o += ll_utf8_encode((uint32_t)lc, o);
        }
        p += k;
    }
    *out_len = (size_t)(o - buf);
    return buf;
}

static int fast_literal_set_match(const ll_fast_re *fr, const char *s) {
    char stackbuf[512];
    size_t flen = 0;
    char *buf = NULL;
    const char *key = s;
    if (fr->caseless) {
        buf = fast_fold_subject(s, stackbuf, sizeof(stackbuf), &flen);
        if (!buf) return 0;
        key = buf;
    } else {
        flen = strlen(s);
    }
    uint64_t h = fast_lit_hash(key, flen);
    size_t slot = (size_t)h & (fr->lit_hash_cap - 1);
    int found = 0;
    size_t probes = 0;
    while (fr->lit_hash[slot] != 0 && probes++ < fr->lit_hash_cap) {
        size_t idx = fr->lit_hash[slot] - 1;
        if (fr->lit_hashes[idx] == h && fr->lit_len[idx] == flen &&
            memcmp(fr->literals + fr->lit_off[idx], key, flen) == 0) {
            found = 1;
            break;
        }
        slot = (slot + 1) & (fr->lit_hash_cap - 1);
    }
    if (buf && buf != stackbuf) free(buf);
    return found;
}

static ll_fast_re *ll_fast_re_compile(const char *pat, int caseless) {
    if (!pat) return NULL;
    size_t plen = strlen(pat);
    ll_fast_re *fr = (ll_fast_re *)calloc(1, sizeof(*fr));
    if (!fr) return NULL;
    fr->caseless = caseless ? 1 : 0;
    int ok = 0;
    int has_alt_or_opt = strchr(pat, '|') != NULL || strchr(pat, '?') != NULL;
    /* Trailing .* with a fixed prefix. */
    if (!has_alt_or_opt && plen >= 2 && pat[plen - 2] == '.' && pat[plen - 1] == '*') {
        ll_fast_atom *atoms = NULL;
        size_t n = 0;
        if (fast_parse_fixed(pat, plen - 2, caseless, &atoms, &n, NULL) == 0) {
            if (fast_add_atoms(fr, atoms, n) == 0) {
                fr->mode = FA_MODE_PREFIX_STAR;
                ok = 1;
            }
            free(atoms);
        }
        if (ok) return fr;
    }
    /* Leading .* with a fixed suffix. */
    if (!has_alt_or_opt && plen >= 2 && pat[0] == '.' && pat[1] == '*') {
        ll_fast_atom *atoms = NULL;
        size_t n = 0;
        if (fast_parse_fixed(pat + 2, plen - 2, caseless, &atoms, &n, NULL) == 0) {
            if (fast_add_atoms(fr, atoms, n) == 0) {
                fr->mode = FA_MODE_SUFFIX_STAR;
                ok = 1;
            }
            free(atoms);
        }
        if (ok) return fr;
    }
    size_t starts[128], lens[128], nb = 0;
    if (fast_split_branches(pat, starts, lens, &nb) != 0) {
        ll_fast_re_free(fr);
        return NULL;
    }
    char **branches = NULL;
    size_t n_branches = 0, cap_branches = 0;
    for (size_t b = 0; b < nb; b++) {
        if (fast_expand_rec(pat + starts[b], lens[b], &branches, &n_branches, &cap_branches, 0) != 0) {
            fast_free_strings(branches, n_branches);
            ll_fast_re_free(fr);
            return NULL;
        }
    }
    /* Deduplicate expanded branches (e.g. NN(:UN?)? produces NN twice). */
    size_t uniq = 0;
    for (size_t i = 0; i < n_branches; i++) {
        int dup = 0;
        for (size_t j = 0; j < uniq; j++) {
            if (strcmp(branches[i], branches[j]) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) {
            free(branches[i]);
        } else {
            branches[uniq++] = branches[i];
        }
    }
    n_branches = uniq;
    if (n_branches == 0 || n_branches > 32) {
        fast_free_strings(branches, n_branches);
        ll_fast_re_free(fr);
        return NULL;
    }
    ll_fast_atom *batoms[32];
    size_t bn[32];
    uint8_t bkind[32];
    int all_lit = 1, all_fixed = 1, all_ok = 1;
    memset(batoms, 0, sizeof(batoms));
    for (size_t b = 0; b < n_branches; b++) {
        const char *bp = branches[b];
        size_t blen = strlen(bp);
        int lit = 1;
        uint8_t kind = FB_FIXED;
        int rc = -1;
        if (blen >= 2 && bp[blen - 2] == '.' && bp[blen - 1] == '*') {
            rc = fast_parse_fixed(bp, blen - 2, caseless, &batoms[b], &bn[b], &lit);
            if (rc == 0) {
                kind = FB_PREFIX_STAR;
                lit = 0;
            }
        } else if (blen >= 2 && bp[0] == '.' && bp[1] == '*') {
            rc = fast_parse_fixed(bp + 2, blen - 2, caseless, &batoms[b], &bn[b], &lit);
            if (rc == 0) {
                kind = FB_SUFFIX_STAR;
                lit = 0;
            }
        } else {
            rc = fast_parse_fixed(bp, blen, caseless, &batoms[b], &bn[b], &lit);
        }
        if (rc != 0) {
            all_ok = 0;
            break;
        }
        bkind[b] = kind;
        if (!lit) all_lit = 0;
        if (kind != FB_FIXED) all_fixed = 0;
    }
    if (all_ok) {
        if (all_fixed && all_lit) {
            fr->mode = FA_MODE_LITERAL_ALT;
            for (size_t b = 0; b < n_branches; b++) {
                if (fast_add_literal(fr, branches[b], strlen(branches[b])) != 0) {
                    all_ok = 0;
                    break;
                }
            }
        } else if (all_fixed) {
            fr->mode = FA_MODE_FIXED;
            for (size_t b = 0; b < n_branches; b++) {
                uint32_t off = (uint32_t)fr->n_atoms;
                if (fast_add_atoms(fr, batoms[b], bn[b]) != 0 ||
                    fast_add_branch(fr, off, (uint32_t)bn[b], FB_FIXED) != 0) {
                    all_ok = 0;
                    break;
                }
            }
        } else if (n_branches == 1 && bkind[0] == FB_PREFIX_STAR) {
            fr->mode = FA_MODE_PREFIX_STAR;
            if (fast_add_atoms(fr, batoms[0], bn[0]) != 0) all_ok = 0;
        } else if (n_branches == 1 && bkind[0] == FB_SUFFIX_STAR) {
            fr->mode = FA_MODE_SUFFIX_STAR;
            if (fast_add_atoms(fr, batoms[0], bn[0]) != 0) all_ok = 0;
        } else {
            fr->mode = FA_MODE_ALT_MIXED;
            for (size_t b = 0; b < n_branches; b++) {
                uint32_t off = (uint32_t)fr->n_atoms;
                if (fast_add_atoms(fr, batoms[b], bn[b]) != 0 ||
                    fast_add_branch(fr, off, (uint32_t)bn[b], bkind[b]) != 0) {
                    all_ok = 0;
                    break;
                }
            }
        }
        ok = all_ok;
    }
    for (size_t b = 0; b < n_branches; b++) free(batoms[b]);
    fast_free_strings(branches, n_branches);
    if (!ok) {
        ll_fast_re_free(fr);
        return NULL;
    }
    return fr;
}

static int fast_atom_match(const ll_fast_atom *a, unsigned char c, int caseless) {
    if (a->kind == FA_ANY) return c != '\n';
    if (a->kind == FA_LIT) {
        if (caseless && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        return c == a->ch;
    }
    return fast_class_bit(a->bits, c);
}

/* Returns 1 match, 0 no match, -1 if the subject needs PCRE2 fallback. */
static int ll_fast_re_match(const ll_fast_re *fr, const char *s) {
    if (fr->mode == FA_MODE_LITERAL_SET) return fast_literal_set_match(fr, s);
    if (fr->mode == FA_MODE_LITERAL_ALT) {
        size_t len = strlen(s);
        if (fr->caseless) {
            for (size_t i = 0; i < len; i++)
                if ((unsigned char)s[i] >= 0x80) return -1;
            for (size_t b = 0; b < fr->n_lits; b++) {
                size_t ll = fr->lit_len[b];
                if (len != ll) continue;
                const char *lit = fr->literals + fr->lit_off[b];
                size_t i = 0;
                for (; i < len; i++) {
                    unsigned char c = (unsigned char)s[i];
                    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
                    if (c != (unsigned char)lit[i]) break;
                }
                if (i == len) return 1;
            }
            return 0;
        }
        for (size_t b = 0; b < fr->n_lits; b++) {
            if (len == fr->lit_len[b] &&
                memcmp(s, fr->literals + fr->lit_off[b], len) == 0)
                return 1;
        }
        return 0;
    }
    if (fr->mode == FA_MODE_FIXED) {
        size_t len = strlen(s);
        /* A fixed pattern can contain . or classes; non-ASCII subjects need
         * codepoint-aware matching, so hand them to PCRE2. */
        for (size_t i = 0; i < len; i++)
            if ((unsigned char)s[i] >= 0x80) return -1;
        for (size_t b = 0; b < fr->n_branches; b++) {
            size_t n = fr->br_len[b];
            if (len != n) continue;
            const ll_fast_atom *atoms = fr->atoms + fr->br_off[b];
            size_t i = 0;
            for (; i < n; i++)
                if (!fast_atom_match(&atoms[i], (unsigned char)s[i], fr->caseless)) break;
            if (i == n) return 1;
        }
        return 0;
    }
    if (fr->mode == FA_MODE_ALT_MIXED) {
        size_t len = strlen(s);
        for (size_t i = 0; i < len; i++)
            if ((unsigned char)s[i] >= 0x80) return -1;
        for (size_t b = 0; b < fr->n_branches; b++) {
            size_t n = fr->br_len[b];
            const ll_fast_atom *atoms = fr->atoms + fr->br_off[b];
            if (fr->br_kind[b] == FB_FIXED) {
                if (len != n) continue;
                size_t i = 0;
                for (; i < n; i++)
                    if (!fast_atom_match(&atoms[i], (unsigned char)s[i], fr->caseless)) break;
                if (i == n) return 1;
            } else if (fr->br_kind[b] == FB_PREFIX_STAR) {
                if (len < n) continue;
                size_t i = 0;
                for (; i < n; i++)
                    if (!fast_atom_match(&atoms[i], (unsigned char)s[i], fr->caseless)) break;
                if (i == n && memchr(s + n, '\n', len - n) == NULL) return 1;
            } else {
                if (len < n) continue;
                size_t off = len - n, i = 0;
                for (; i < n; i++)
                    if (!fast_atom_match(&atoms[i], (unsigned char)s[off + i], fr->caseless)) break;
                if (i == n && memchr(s, '\n', off) == NULL) return 1;
            }
        }
        return 0;
    }
    size_t len = strlen(s);
    size_t n = fr->n_atoms;
    if (len < n) return 0;
    if (fr->mode == FA_MODE_PREFIX_STAR) {
        /* Atoms match the first n codepoints; all bytes there must be ASCII. */
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)s[i];
            if (c >= 0x80) return -1;
            if (!fast_atom_match(&fr->atoms[i], c, fr->caseless)) return 0;
        }
        if (n < len && memchr(s + n, '\n', len - n) != NULL) return 0;
        return 1;
    }
    size_t off = len - n;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[off + i];
        if (c >= 0x80) return -1;
        if (!fast_atom_match(&fr->atoms[i], c, fr->caseless)) return 0;
    }
    if (off > 0 && memchr(s, '\n', off) != NULL) return 0;
    return 1;
}

int ll_regex_literal_alternatives(const ll_regex *re, char ***out, size_t *out_n) {
    if (out) *out = NULL;
    if (out_n) *out_n = 0;
    if (!re || !re->fast || !out || !out_n) return -1;
    const ll_fast_re *fr = (const ll_fast_re *)re->fast;
    if (fr->mode != FA_MODE_LITERAL_ALT && fr->mode != FA_MODE_LITERAL_SET) return -1;
    char **items = NULL;
    if (fr->n_lits > 0) {
        items = (char **)calloc(fr->n_lits, sizeof(char *));
        if (!items) return -1;
        for (size_t i = 0; i < fr->n_lits; i++) {
            items[i] = strndup(fr->literals + fr->lit_off[i], fr->lit_len[i]);
            if (!items[i]) {
                ll_regex_literal_alternatives_free(items, i);
                return -1;
            }
        }
    }
    *out = items;
    *out_n = fr->n_lits;
    return 0;
}

void ll_regex_literal_alternatives_free(char **items, size_t n) {
    if (!items) return;
    for (size_t i = 0; i < n; i++) free(items[i]);
    free(items);
}

void ll_regex_pool_free(ll_regex_pool *pool) {
    if (!pool) return;
    for (size_t i = 0; i < pool->n; i++) {
        if (pool->items[i]) {
            pcre2_code_free(pool->items[i]->code);
            ll_fast_re_free(pool->items[i]->fast);
            free(pool->items[i]);
        }
    }
    free(pool->items);
    pool->items = NULL;
    pool->n = pool->cap = 0;
}

static void pool_add(ll_regex_pool *pool, ll_regex *re) {
    if (!pool) return;
    if (pool->n == pool->cap) {
        size_t nc = pool->cap ? pool->cap * 2 : 64;
        ll_regex **ni = (ll_regex **)realloc(pool->items, nc * sizeof(ll_regex *));
        if (!ni) return;
        pool->items = ni;
        pool->cap = nc;
    }
    pool->items[pool->n++] = re;
}

/* Translate the small Java-specific syntax subset used by LanguageTool data
 * to PCRE2 syntax. */
static int is_hex4(const char *p) {
    for (int k = 0; k < 4; k++) {
        char c = p[k];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return 0;
    }
    return 1;
}

/* Find the closing ']' of a Java character class starting at start (which
 * points at '['). Nested '[' ... ']' operands (used by class intersection)
 * are balanced. Returns the index of the closing ']' or 0 if not found. */
static size_t find_java_class_end(const char *p, size_t len, size_t start) {
    int depth = 0;
    for (size_t i = start; i < len;) {
        if (p[i] == '\\' && i + 1 < len) { i += 2; continue; }
        if (p[i] == '[') { depth++; i++; continue; }
        if (p[i] == ']') {
            depth--;
            if (depth == 0) return i;
            i++;
            continue;
        }
        i++;
    }
    return 0;
}

/* Emit a Java class operand (contents of one side of '&&') as a PCRE2
 * character class. */
static int append_class_operand(char **out, size_t *o, size_t *cap, const char *s, size_t n) {
    int already = n >= 2 && s[0] == '[' && s[n - 1] == ']';
    size_t need = n + (already ? 0 : 2) + 4;
    while (*o + need >= *cap) {
        *cap *= 2;
        char *tmp = (char *)realloc(*out, *cap);
        if (!tmp) return -1;
        *out = tmp;
    }
    if (already) {
        memcpy(*out + *o, s, n);
        *o += n;
    } else {
        (*out)[(*o)++] = '[';
        memcpy(*out + *o, s, n);
        *o += n;
        (*out)[(*o)++] = ']';
    }
    return 0;
}

static int norm_append(char **out, size_t *cap, size_t *o, const char *s, size_t n) {
    if (*o + n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 64;
        while (nc < *o + n + 1) nc *= 2;
        char *no = (char *)realloc(*out, nc);
        if (!no) return -1;
        *out = no;
        *cap = nc;
    }
    memcpy(*out + *o, s, n);
    *o += n;
    (*out)[*o] = '\0';
    return 0;
}

static char *normalize_java_regex(const char *pattern, int ascii_boundary) {
    size_t len = strlen(pattern);
    size_t cap = len * 4 + 64, o = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    int in_class = 0;
    int class_union = 0; /* open nested classes: Java [a[bc]] is [abc] */
    int uflag = 0; /* Java UNICODE_CHARACTER_CLASS, off by default */
    unsigned char ustack[256];
    size_t usp = 0;
    for (size_t i = 0; i < len;) {
        if (pattern[i] == '\\' && i + 1 < len) {
            /* Java POSIX ASCII classes that PCRE2 doesn't know under these names. */
            if (strncmp(pattern + i, "\\p{Punct}", 9) == 0) {
                static const char *punct = "[!\"#$%&'()*+,\\-./:;<=>?@\\[\\\\\\]^_`{|}~]";
                size_t pl = strlen(punct);
                while (o + pl + 1 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                memcpy(out + o, punct, pl);
                o += pl;
                i += 9;
                continue;
            }
            if (strncmp(pattern + i, "\\p{Alpha}", 9) == 0) {
                static const char *alpha = "[A-Za-z]";
                size_t pl = strlen(alpha);
                while (o + pl + 1 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                memcpy(out + o, alpha, pl);
                o += pl;
                i += 9;
                continue;
            }
            if ((unsigned char)pattern[i + 1] >= 0x80) {
                /* Drop backslash before non-ASCII punctuation (Java allows \—, PCRE2 does not). */
                if (o + 1 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                out[o++] = pattern[i + 1];
                i += 2;
                continue;
            }
            if (pattern[i + 1] == 'u' && i + 5 < len && is_hex4(pattern + i + 2)) {
                if (o + 10 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                unsigned hi = 0, lo = 0;
                sscanf(pattern + i + 2, "%4x", &hi);
                if (hi >= 0xD800 && hi < 0xDC00 && i + 11 < len && pattern[i + 6] == '\\' &&
                    pattern[i + 7] == 'u' && is_hex4(pattern + i + 8))
                    sscanf(pattern + i + 8, "%4x", &lo);
                if (lo >= 0xDC00 && lo < 0xE000) { /* a surrogate pair is one code point */
                    o += (size_t)snprintf(out + o, 10, "\\x{%x}", 0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00));
                    i += 12;
                    continue;
                }
                out[o++] = '\\';
                out[o++] = 'x';
                out[o++] = '{';
                for (size_t k = 0; k < 4; k++) out[o++] = pattern[i + 2 + k];
                out[o++] = '}';
                i += 6;
                continue;
            }
            if (!uflag) {
                char esc = pattern[i + 1];
                const char *rep = NULL;
                if (!in_class) {
                    switch (esc) {
                        case 'w': rep = "[A-Za-z0-9_]"; break;
                        case 'W': rep = "[^A-Za-z0-9_]"; break;
                        case 'd': rep = "[0-9]"; break;
                        case 'D': rep = "[^0-9]"; break;
                        case 's': rep = "[ \t\n\x0B\f\r]"; break;
                        case 'S': rep = "[^ \t\n\x0B\f\r]"; break;
                        case 'b':
                            if (ascii_boundary)
                                rep = "(?:(?<![A-Za-z0-9_])(?=[A-Za-z0-9_])|(?<=[A-Za-z0-9_])(?![A-Za-z0-9_]))";
                            break;
                        case 'B':
                            if (ascii_boundary)
                                rep = "(?:(?<=[A-Za-z0-9_])(?=[A-Za-z0-9_])|(?<![A-Za-z0-9_])(?![A-Za-z0-9_]))";
                            break;
                        default: break;
                    }
                } else {
                    switch (esc) {
                        case 'w': rep = "A-Za-z0-9_"; break;
                        case 'd': rep = "0-9"; break;
                        case 's': rep = " \t\n\x0B\f\r"; break;
                        case 'W': rep = "\\x00-\\x2F\\x3A-\\x40\\x5B-\\x5E\\x60\\x7B-\\x{10FFFF}"; break;
                        case 'D': rep = "\\x00-\\x2F\\x3A-\\x{10FFFF}"; break;
                        case 'S': rep = "\\x00-\\x08\\x0E-\\x1F\\x21-\\x{10FFFF}"; break;
                        default: break;
                    }
                }
                if (rep) {
                    if (norm_append(&out, &cap, &o, rep, strlen(rep)) != 0) { free(out); return NULL; }
                    i += 2;
                    continue;
                }
            }
            if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
            out[o++] = pattern[i++];
            out[o++] = pattern[i++];
            continue;
        }
        if (pattern[i] == '[' && !in_class) {
            /* Java class intersection: [A&&B] matches one char in both A and B.
             * PCRE2 has no '&&' operator, so translate it to lookahead + class. */
            size_t first_close = 0;
            int has_and = 0;
            for (size_t k = i + 1; k < len;) {
                if (pattern[k] == '\\' && k + 1 < len) { k += 2; continue; }
                if (pattern[k] == ']' && k > i + 1 && !(k == i + 2 && pattern[i + 1] == '^')) {
                    first_close = k;
                    break;
                }
                if (pattern[k] == '&' && k + 1 < len && pattern[k + 1] == '&') has_and = 1;
                k++;
            }
            if (has_and && first_close) {
                size_t end = find_java_class_end(pattern, len, i);
                if (end) {
                    /* Split the class contents on top-level "&&". */
                    size_t parts_start[8], parts_len[8];
                    int nparts = 0, depth = 0;
                    size_t seg = i + 1;
                    for (size_t k = i + 1; k < end;) {
                        if (pattern[k] == '\\' && k + 1 < len) { k += 2; continue; }
                        if (pattern[k] == '[') { depth++; k++; continue; }
                        if (pattern[k] == ']') { if (depth > 0) depth--; k++; continue; }
                        if (depth == 0 && pattern[k] == '&' && k + 1 < end && pattern[k + 1] == '&') {
                            if (nparts < 8) {
                                parts_start[nparts] = seg;
                                parts_len[nparts] = k - seg;
                                nparts++;
                            }
                            k += 2;
                            seg = k;
                            continue;
                        }
                        k++;
                    }
                    if (nparts < 8) {
                        parts_start[nparts] = seg;
                        parts_len[nparts] = end - seg;
                        nparts++;
                    }
                    if (nparts >= 2) {
                        while (o + 8 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                        memcpy(out + o, "(?:", 3); o += 3;
                        int ok = 1;
                        for (int pi = 0; pi < nparts - 1 && ok; pi++) {
                            while (o + 8 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                            memcpy(out + o, "(?=", 3); o += 3;
                            if (append_class_operand(&out, &o, &cap, pattern + parts_start[pi], parts_len[pi]) != 0) { ok = 0; break; }
                            while (o + 4 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                            out[o++] = ')';
                        }
                        if (ok && append_class_operand(&out, &o, &cap, pattern + parts_start[nparts - 1], parts_len[nparts - 1]) != 0) ok = 0;
                        if (!ok) { free(out); return NULL; }
                        while (o + 4 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                        out[o++] = ')';
                        i = end + 1;
                        continue;
                    }
                }
            }
            in_class = 1;
            if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
            out[o++] = pattern[i++];
            if (i < len && pattern[i] == '^') {
                if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                out[o++] = pattern[i++];
            }
            if (i < len && pattern[i] == ']') {
                if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                out[o++] = pattern[i++];
            }
            /* Java treats a leading '.' or '=' as a literal class member,
             * while PCRE2 parses "[." / "[=" as POSIX collating/equivalence
             * syntax (e.g. French grammar's "[...]"). Escape it. */
            if (i < len && (pattern[i] == '.' || pattern[i] == '=')) {
                if (o + 3 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                out[o++] = '\\';
                out[o++] = pattern[i++];
            }
            continue;
        }
        if (pattern[i] == '[' && in_class && pattern[i + 1] != '^' && pattern[i + 1] != ':' &&
            find_java_class_end(pattern, len, i)) {
            class_union++;
            i++;
            if (i < len && pattern[i] == '-') { /* literal at the start of the nested class */
                if (norm_append(&out, &cap, &o, "\\-", 2) != 0) { free(out); return NULL; }
                i++;
            }
            continue;
        }
        if (pattern[i] == ']' && in_class && class_union > 0) {
            class_union--;
            i++;
            if (o >= 2 && out[o - 1] == '-' && out[o - 2] != '\\') { /* literal at its end */
                o--;
                if (norm_append(&out, &cap, &o, "\\-", 2) != 0) { free(out); return NULL; }
            }
            continue;
        }
        if (pattern[i] == ']' && in_class) {
            in_class = 0;
            if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
            out[o++] = pattern[i++];
            continue;
        }
        if (!in_class && (pattern[i] == '^' || pattern[i] == '$') && i + 1 < len) {
            /* Java accepts quantifiers after anchors (e.g. PRP$?, /^+). They are
             * zero-width in Java, so keep the anchor and drop the quantifier. */
            char nxt = pattern[i + 1];
            if (nxt == '+' || nxt == '*' || nxt == '?') {
                if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                out[o++] = pattern[i];
                i += 2;
                continue;
            }
            if (nxt == '{') {
                size_t j = i + 2;
                int digits = 0;
                while (j < len && pattern[j] >= '0' && pattern[j] <= '9') { j++; digits = 1; }
                if (j < len && pattern[j] == ',') {
                    j++;
                    while (j < len && pattern[j] >= '0' && pattern[j] <= '9') j++;
                }
                if (digits && j < len && pattern[j] == '}') {
                    if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
                    out[o++] = pattern[i];
                    i = j + 1;
                    continue;
                }
            }
        }
        if (pattern[i] == '{' && !in_class && o > 0 &&
            (out[o - 1] == '*' || out[o - 1] == '+' || out[o - 1] == '?' ||
             (out[o - 1] == '}' && o >= 4 && out[o - 2] >= '0' && out[o - 2] <= '9'))) {
            /* Java permits a quantifier after a quantified atom; PCRE2 rejects it.
             * Java ignores the extra quantifier, so drop it. */
            size_t j = i + 1;
            if (j < len && pattern[j] >= '0' && pattern[j] <= '9') {
                while (j < len && pattern[j] >= '0' && pattern[j] <= '9') j++;
                if (j < len && pattern[j] == ',') {
                    j++;
                    while (j < len && pattern[j] >= '0' && pattern[j] <= '9') j++;
                }
                if (j < len && pattern[j] == '}') {
                    i = j + 1;
                    continue;
                }
            }
        }
        if (pattern[i] == '(' && i + 1 < len && pattern[i + 1] == '?') {
            /* Inline flag group: (?flags) or (?flags:...) or (?-flags).
             * Java U = UNICODE_CHARACTER_CLASS (toggle our uflag; never pass
             * U to PCRE2, where it means ungreedy). Lowercase u = UNICODE_CASE
             * is already provided by PCRE2 UTF + CASELESS. */
            size_t j = i + 2;
            int looks_flags = 1;
            while (j < len && pattern[j] != ')' && pattern[j] != ':') {
                char c = pattern[j];
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) {
                    looks_flags = 0;
                    break;
                }
                j++;
            }
            if (looks_flags && j < len && (pattern[j] == ')' || pattern[j] == ':')) {
                char pos[64], neg[64];
                size_t np = 0, nn = 0;
                int negating = 0;
                int new_u = uflag;
                for (size_t k = i + 2; k < j; k++) {
                    char c = pattern[k];
                    if (c == '-') { negating = 1; continue; }
                    if (c == 'U') { new_u = negating ? 0 : 1; continue; }
                    if (c == 'u') continue;
                    if (negating) { if (nn + 1 < sizeof(neg)) neg[nn++] = c; }
                    else { if (np + 1 < sizeof(pos)) pos[np++] = c; }
                }
                int scoped = pattern[j] == ':';
                if (scoped) {
                    if (usp >= sizeof(ustack)) { free(out); return NULL; }
                    ustack[usp++] = (unsigned char)uflag;
                    uflag = new_u;
                    if (np > 0 || nn > 0) {
                        if (norm_append(&out, &cap, &o, "(?", 2) != 0) { free(out); return NULL; }
                        if (np > 0 && norm_append(&out, &cap, &o, pos, np) != 0) { free(out); return NULL; }
                        if (nn > 0) {
                            if (norm_append(&out, &cap, &o, "-", 1) != 0 ||
                                norm_append(&out, &cap, &o, neg, nn) != 0) { free(out); return NULL; }
                        }
                        if (norm_append(&out, &cap, &o, ":", 1) != 0) { free(out); return NULL; }
                    } else {
                        if (norm_append(&out, &cap, &o, "(?:", 3) != 0) { free(out); return NULL; }
                    }
                } else {
                    uflag = new_u;
                    if (np > 0 || nn > 0) {
                        if (norm_append(&out, &cap, &o, "(?", 2) != 0) { free(out); return NULL; }
                        if (np > 0 && norm_append(&out, &cap, &o, pos, np) != 0) { free(out); return NULL; }
                        if (nn > 0) {
                            if (norm_append(&out, &cap, &o, "-", 1) != 0 ||
                                norm_append(&out, &cap, &o, neg, nn) != 0) { free(out); return NULL; }
                        }
                        if (norm_append(&out, &cap, &o, ")", 1) != 0) { free(out); return NULL; }
                    }
                }
                i = j + 1;
                continue;
            }
        }
        if (pattern[i] == '(') {
            if (usp >= sizeof(ustack)) { free(out); return NULL; }
            ustack[usp++] = (unsigned char)uflag;
        } else if (pattern[i] == ')' && !in_class) {
            if (usp > 0) uflag = ustack[--usp];
        }
        if (o + 2 >= cap) { cap *= 2; out = (char *)realloc(out, cap); if (!out) return NULL; }
        out[o++] = pattern[i++];
    }
    out[o] = '\0';
    return out;
}

/* End of the regex item (escape, class, group or character) starting at i. */
static size_t re_item_end(const char *p, size_t len, size_t i) {
    if (p[i] == '\\') return i + 2 < len ? i + 2 : len;
    if (p[i] == '[') {
        size_t j = i + 1;
        if (j < len && p[j] == '^') j++;
        if (j < len && p[j] == ']') j++;
        while (j < len && p[j] != ']') j += p[j] == '\\' ? 2 : 1;
        return j < len ? j + 1 : len;
    }
    if (p[i] == '(') {
        size_t j = i + 1;
        while (j < len && p[j] != ')') j = re_item_end(p, len, j);
        return j < len ? j + 1 : len;
    }
    return i + 1;
}

static int re_count_captures(const char *p) {
    int n = 0;
    size_t len = strlen(p);
    for (size_t i = 0; i < len;) {
        if (p[i] == '(') {
            if (p[i + 1] != '?' && p[i + 1] != '*') n++;
            i++;
        } else {
            i = re_item_end(p, len, i);
        }
    }
    return n;
}

/* Splits p[start, end) in two at the "|" closest to the middle, going into the
 * largest group when there is none. The text up to *cut stays in the first
 * half and the text after it in the second one; both keep what surrounds the
 * group, [*open, *close). Fails if something before the group could match in
 * several ways, since the order of preference would change. */
static int re_find_split(const char *p, size_t start, size_t end, size_t *open, size_t *cut, size_t *close) {
    size_t mid = start + (end - start) / 2, best = 0, group = 0, group_end = 0;
    int deterministic = 1, group_ok = 0;
    for (size_t i = start; i < end;) {
        size_t next = re_item_end(p, end, i);
        if (p[i] == '|') {
            if (!best || (i > mid ? i - mid : mid - i) < (best > mid ? best - mid : mid - best)) best = i;
        } else if (p[i] == '*' || p[i] == '+' || p[i] == '?' || p[i] == '{') {
            if (group_end == i) group_ok = 0; /* the group is quantified */
            deterministic = 0;
        } else if (p[i] == '(') {
            int around = i + 2 < end && p[i + 1] == '?' && strchr("=!<", p[i + 2]);
            if (!around) {
                if (next - i > group_end - group) {
                    group = i;
                    group_end = next;
                    group_ok = deterministic;
                }
                deterministic = 0;
            }
        }
        i = next;
    }
    if (best) {
        *open = start;
        *cut = best;
        *close = end;
        return 0;
    }
    if (!group_end || !group_ok) return -1;
    size_t inner = group + 1;
    if (p[inner] == '?') {
        if (p[inner + 1] != ':') return -1;
        inner += 2;
    }
    return re_find_split(p, inner, group_end - 1, open, cut, close);
}

static ll_regex *compile_split(ll_regex_pool *pool, const char *pat, uint32_t options, int depth) {
    int errcode = 0;
    PCRE2_SIZE erroffset = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)pat, PCRE2_ZERO_TERMINATED, options, &errcode, &erroffset, NULL);
    if (code) {
        ll_regex *re = (ll_regex *)calloc(1, sizeof(ll_regex));
        if (!re) {
            pcre2_code_free(code);
            return NULL;
        }
        re->code = code;
        pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &re->capture_count);
        pool_add(pool, re);
        return re;
    }
    size_t len = strlen(pat), open, cut, close;
    if (errcode != PCRE2_ERROR_PATTERN_TOO_LARGE || depth > 12 ||
        re_find_split(pat, 0, len, &open, &cut, &close) != 0)
        return NULL;
    char *a = (char *)malloc(len + 1), *b = (char *)malloc(len + 1);
    ll_regex *first = NULL, *second = NULL;
    if (a && b) {
        memcpy(a, pat, cut);
        memcpy(a + cut, pat + close, len - close + 1);
        memcpy(b, pat, open);
        memcpy(b + open, pat + cut + 1, len - cut);
        int n = re_count_captures(pat);
        if (re_count_captures(a) == n && re_count_captures(b) == n &&
            (first = compile_split(pool, a, options, depth + 1)) != NULL)
            second = compile_split(pool, b, options, depth + 1);
    }
    free(a);
    free(b);
    if (!second) return NULL;
    ll_regex *last = first;
    while (last->next) last = last->next;
    last->next = second;
    return first;
}

int ll_regex_search(const ll_regex *re, const char *s, size_t len, size_t pos, pcre2_match_data *md) {
    const ll_regex *best = NULL;
    PCRE2_SIZE best_start = 0;
    int rc = PCRE2_ERROR_NOMATCH;
    for (const ll_regex *r = re; r; r = r->next) {
        rc = pcre2_match(r->code, (PCRE2_SPTR)s, len, pos, 0, md, NULL);
        if (!re->next) return rc;
        PCRE2_SIZE start = pcre2_get_ovector_pointer(md)[0];
        if (rc >= 0 && (!best || start < best_start)) {
            best = r;
            best_start = start;
        }
    }
    return best ? pcre2_match(best->code, (PCRE2_SPTR)s, len, pos, 0, md, NULL) : PCRE2_ERROR_NOMATCH;
}

int ll_regex_compile(ll_regex_pool *pool, const char *pattern, int case_insensitive,
                     int full_match, ll_regex **out, char *err, size_t errsz) {
    return ll_regex_compile_flags(pool, pattern, case_insensitive, full_match, 0, out, err,
                                  errsz);
}

int ll_regex_compile_flags(ll_regex_pool *pool, const char *pattern, int case_insensitive,
                           int full_match, unsigned flags, ll_regex **out, char *err,
                           size_t errsz) {
    char *norm = normalize_java_regex(pattern, (flags & LL_REGEX_ASCII_BOUNDARY) != 0);
    if (!norm) {
        ll_set_error(err, errsz, "out of memory compiling regex");
        return -1;
    }
    char *wrapped = NULL;
    const char *use = norm;
    if (full_match) {
        size_t n = strlen(norm);
        wrapped = (char *)malloc(n + 16);
        if (!wrapped) {
            free(norm);
            ll_set_error(err, errsz, "out of memory compiling regex");
            return -1;
        }
        sprintf(wrapped, "\\A(?:%s)\\z", norm);
        use = wrapped;
    }
    if (full_match && strlen(norm) >= 4096) {
        ll_fast_re *fr = (ll_fast_re *)calloc(1, sizeof(ll_fast_re));
        if (fr && fast_compile_literal_set(fr, norm, case_insensitive) == 0) {
            ll_regex *re = (ll_regex *)calloc(1, sizeof(ll_regex));
            if (re) {
                re->code = NULL;
                re->capture_count = 0;
                re->fast = fr;
                re->jit = 0;
                pool_add(pool, re);
                *out = re;
                free(norm);
                free(wrapped);
                return 0;
            }
            ll_fast_re_free(fr);
        } else {
            ll_fast_re_free(fr);
        }
    }
    uint32_t options = PCRE2_UTF | PCRE2_UCP;
    if (case_insensitive) options |= PCRE2_CASELESS;
    int errcode = 0;
    PCRE2_SIZE erroffset = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)use, PCRE2_ZERO_TERMINATED, options,
                                     &errcode, &erroffset, NULL);
    if (!code) {
        if (full_match) {
            ll_fast_re *fr = (ll_fast_re *)calloc(1, sizeof(ll_fast_re));
            if (fr && fast_compile_literal_set(fr, norm, case_insensitive) == 0) {
                ll_regex *re = (ll_regex *)calloc(1, sizeof(ll_regex));
                if (re) {
                    re->code = NULL;
                    re->capture_count = 0;
                    re->fast = fr;
                    re->jit = 0;
                    pool_add(pool, re);
                    *out = re;
                    free(norm);
                    free(wrapped);
                    return 0;
                }
                ll_fast_re_free(fr);
            } else {
                ll_fast_re_free(fr);
            }
        }
        if (errcode == PCRE2_ERROR_PATTERN_TOO_LARGE && (flags & LL_REGEX_SPLIT) &&
            (*out = compile_split(pool, use, options, 0)) != NULL) {
            free(norm);
            free(wrapped);
            return 0;
        }
        PCRE2_UCHAR msg[256];
        pcre2_get_error_message(errcode, msg, sizeof(msg));
        ll_set_error(err, errsz, "regex \"%s\": %s at offset %zu", pattern, (char *)msg, (size_t)erroffset);
        free(norm);
        free(wrapped);
        return -1;
    }
    free(norm);
    free(wrapped);
    int jit_ok = pcre2_jit_compile(code, PCRE2_JIT_COMPLETE) == 0;
    uint32_t cc = 0;
    pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &cc);
    ll_regex *re = (ll_regex *)calloc(1, sizeof(ll_regex));
    if (!re) {
        pcre2_code_free(code);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    re->code = code;
    re->capture_count = cc;
    re->jit = jit_ok;
    if (full_match) re->fast = ll_fast_re_compile(pattern, case_insensitive);
    pool_add(pool, re);
    *out = re;
    return 0;
}

static tss_t ll_md_key;
static once_flag ll_md_once = ONCE_FLAG_INIT;
static int ll_md_ready = 0;
static _Thread_local pcre2_match_data *ll_md_tls;

static void ll_md_destroy(void *p) {
    ll_md_tls = NULL;
    if (p) pcre2_match_data_free((pcre2_match_data *)p);
}

static void ll_md_init(void) {
    if (tss_create(&ll_md_key, ll_md_destroy) == thrd_success) ll_md_ready = 1;
}

static pcre2_match_data *ll_match_data_get(void) {
    if (ll_md_tls) return ll_md_tls;
    call_once(&ll_md_once, ll_md_init);
    if (!ll_md_ready) return NULL;
    pcre2_match_data *md = pcre2_match_data_create(32, NULL);
    if (!md) return NULL;
    if (tss_set(ll_md_key, md) != thrd_success) {
        pcre2_match_data_free(md);
        return NULL;
    }
    ll_md_tls = md;
    return md;
}

int ll_regex_match(const ll_regex *re, const char *s) {
    if (!re) return 0;
    if (re->fast) {
        int fr = ll_fast_re_match((const ll_fast_re *)re->fast, s);
        if (fr >= 0) return fr;
    }
    if (!re->code) return 0;
    pcre2_match_data *md = ll_match_data_get();
    if (!md) {
        md = pcre2_match_data_create(16, NULL);
        if (!md) return 0;
        int rc = pcre2_match(re->code, (PCRE2_SPTR)s, PCRE2_ZERO_TERMINATED, 0, 0, md, NULL);
        pcre2_match_data_free(md);
        return rc >= 0;
    }
    size_t slen = strlen(s);
    int rc;
    if (re->jit)
        rc = pcre2_jit_match(re->code, (PCRE2_SPTR)s, slen, 0, 0, md, NULL);
    else
        rc = pcre2_match(re->code, (PCRE2_SPTR)s, slen, 0, 0, md, NULL);
    return rc >= 0;
}

/* Append bytes to a growable buffer. */
typedef struct {
    char *data;
    size_t len, cap;
} sbuf;

static int sbuf_reserve(sbuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < b->len + extra + 1) nc *= 2;
    char *nd = (char *)realloc(b->data, nc);
    if (!nd) return -1;
    b->data = nd;
    b->cap = nc;
    return 0;
}

static int sbuf_append_n(sbuf *b, const char *s, size_t n) {
    if (sbuf_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

/* Expands a Java replacement template for one match. */
static int expand_replacement(sbuf *out, const char *repl, const char *src,
                              PCRE2_SIZE *ovec, int n_groups) {
    size_t rlen = strlen(repl);
    for (size_t i = 0; i < rlen;) {
        char c = repl[i];
        if (c == '\\' && i + 1 < rlen) {
            char next = repl[i + 1];
            if (next == '$') {
                if (sbuf_append_n(out, "$", 1) != 0) return -1;
            } else if (next == '\\') {
                if (sbuf_append_n(out, "\\", 1) != 0) return -1;
            } else {
                if (sbuf_append_n(out, &next, 1) != 0) return -1;
            }
            i += 2;
            continue;
        }
        if (c == '$' && i + 1 < rlen) {
            char next = repl[i + 1];
            if (next == '{') {
                size_t end = i + 2;
                while (end < rlen && repl[end] != '}') end++;
                if (end < rlen) {
                    char numbuf[32];
                    size_t nl = end - (i + 2);
                    if (nl < sizeof(numbuf)) {
                        memcpy(numbuf, repl + i + 2, nl);
                        numbuf[nl] = '\0';
                        char *ep = NULL;
                        long g = strtol(numbuf, &ep, 10);
                        if (ep && *ep == '\0' && g >= 0 && g < n_groups) {
                            if (ovec[2 * g] != PCRE2_UNSET && ovec[2 * g + 1] != PCRE2_UNSET) {
                                if (sbuf_append_n(out, src + ovec[2 * g], ovec[2 * g + 1] - ovec[2 * g]) != 0) return -1;
                            }
                            i = end + 1;
                            continue;
                        }
                    }
                }
                if (sbuf_append_n(out, "$", 1) != 0) return -1;
                i++;
                continue;
            }
            if (next >= '0' && next <= '9') {
                size_t j = i + 1;
                while (j < rlen && repl[j] >= '0' && repl[j] <= '9') j++;
                /* Java uses the longest prefix that is a valid group number. */
                size_t gend = j;
                long g = -1;
                while (gend > i + 1) {
                    char numbuf[32];
                    size_t nl = gend - (i + 1);
                    if (nl >= sizeof(numbuf)) {
                        gend--;
                        continue;
                    }
                    memcpy(numbuf, repl + i + 1, nl);
                    numbuf[nl] = '\0';
                    long v = strtol(numbuf, NULL, 10);
                    if (v >= 0 && v < n_groups) {
                        g = v;
                        break;
                    }
                    gend--;
                }
                if (g >= 0) {
                    if (ovec[2 * g] != PCRE2_UNSET && ovec[2 * g + 1] != PCRE2_UNSET) {
                        if (sbuf_append_n(out, src + ovec[2 * g], ovec[2 * g + 1] - ovec[2 * g]) != 0) return -1;
                    }
                    i = gend;
                    continue;
                }
                if (sbuf_append_n(out, "$", 1) != 0) return -1;
                i++;
                continue;
            }
        }
        if (sbuf_append_n(out, &c, 1) != 0) return -1;
        i++;
    }
    return 0;
}

char *ll_regex_replace_all(const ll_regex *re, const char *src, const char *repl) {
    if (!re || !re->code) return strdup(src ? src : "");
    if (!repl) repl = "";
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    if (!md) return NULL;
    uint32_t capture_count = 0;
    pcre2_pattern_info(re->code, PCRE2_INFO_CAPTURECOUNT, &capture_count);
    int n_groups = (int)capture_count + 1;
    size_t slen = strlen(src);
    sbuf out = {0};
    if (sbuf_reserve(&out, slen + 1) != 0) {
        pcre2_match_data_free(md);
        return NULL;
    }
    out.data[0] = '\0';
    size_t pos = 0;
    int matched_any = 0;
    while (pos <= slen) {
        int rc = pcre2_match(re->code, (PCRE2_SPTR)src, slen, pos, 0, md, NULL);
        if (rc < 0) break;
        matched_any = 1;
        PCRE2_SIZE *ovec = pcre2_get_ovector_pointer(md);
        if (ovec[0] > pos) {
            if (sbuf_append_n(&out, src + pos, ovec[0] - pos) != 0) goto oom;
        }
        (void)rc;
        if (expand_replacement(&out, repl, src, ovec, n_groups) != 0) goto oom;
        if (ovec[1] == ovec[0]) {
            /* zero-length match: advance one UTF-8 character */
            if (ovec[1] >= slen) {
                pos = ovec[1] + 1;
                break;
            }
            size_t adv = 1;
            while (pos + adv < slen && ((unsigned char)src[pos + adv] & 0xC0) == 0x80) adv++;
            if (sbuf_append_n(&out, src + ovec[1], adv) != 0) goto oom;
            pos = ovec[1] + adv;
        } else {
            pos = ovec[1];
        }
    }
    if (!matched_any) {
        pcre2_match_data_free(md);
        free(out.data);
        return strdup(src);
    }
    if (pos < slen) {
        if (sbuf_append_n(&out, src + pos, slen - pos) != 0) goto oom;
    }
    pcre2_match_data_free(md);
    return out.data;
oom:
    pcre2_match_data_free(md);
    free(out.data);
    return NULL;
}

char *ll_regex_replace_first(const ll_regex *re, const char *src, const char *repl) {
    if (!re || !re->code) return strdup(src ? src : "");
    if (!repl) repl = "";
    size_t slen = strlen(src ? src : "");
    const char *s = src ? src : "";
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re->code, NULL);
    if (!md) return NULL;
    int rc = pcre2_match(re->code, (PCRE2_SPTR)s, slen, 0, 0, md, NULL);
    if (rc < 0) {
        pcre2_match_data_free(md);
        return strdup(s);
    }
    uint32_t capture_count = 0;
    pcre2_pattern_info(re->code, PCRE2_INFO_CAPTURECOUNT, &capture_count);
    int n_groups = (int)capture_count + 1;
    PCRE2_SIZE *ovec = pcre2_get_ovector_pointer(md);
    sbuf out = {0};
    if (sbuf_reserve(&out, slen + 1) != 0) {
        pcre2_match_data_free(md);
        return NULL;
    }
    out.data[0] = '\0';
    if (ovec[0] > 0 && sbuf_append_n(&out, s, ovec[0]) != 0) goto oom;
    if (expand_replacement(&out, repl, s, ovec, n_groups) != 0) goto oom;
    if (ovec[1] < slen && sbuf_append_n(&out, s + ovec[1], slen - ovec[1]) != 0) goto oom;
    pcre2_match_data_free(md);
    return out.data;
oom:
    pcre2_match_data_free(md);
    free(out.data);
    return NULL;
}
