#include "lang/de/german.h"
#include "core/utf8.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Port of GermanChunker. Its OpenRegex expressions over tokens are compiled to
 * position automata: one bit per <token>, with the longest match winning as in
 * edu.washington.cs.knowitall.regex.FiniteAutomaton. */

enum { CHUNK_O = 1, CHUNK_B_NP = 2, CHUNK_I_NP = 4, CHUNK_NPS = 8, CHUNK_NPP = 16, CHUNK_PP = 32 };
static const char *const chunk_names[] = {"O", "B-NP", "I-NP", "NPS", "NPP", "PP"};

typedef struct {
    const char *expr;
    int phrase; /* CHUNK_*; 0 = B-NP for the first token and I-NP for the others */
    int overwrite;
} chunk_rule;

#include "lang/de/german_chunker_data.inc"

#define N_BASIC (sizeof(basic_chunks) / sizeof(basic_chunks[0]))
#define N_PHRASE (sizeof(phrase_chunks) / sizeof(phrase_chunks[0]))
#define MAX_ITEMS 160
#define MAX_POSITIONS 32

typedef enum { TEST_WORD, TEST_REGEX, TEST_CHUNK, TEST_POS, TEST_POS_REGEX } test_kind;

typedef struct {
    test_kind kind;
    char *value;
    ll_regex *re;
    unsigned chunks; /* TEST_CHUNK */
} token_test;

/* A logic expression in postfix order: a test index or one of these. */
enum { OP_NOT = -1, OP_AND = -2, OP_OR = -3, OP_END = -4 };

typedef struct {
    const chunk_rule *rule;
    int logic[MAX_POSITIONS]; /* offset into chunker.logic */
    uint64_t first, last, follow[MAX_POSITIONS];
    int n;
} automaton;

typedef struct ll_german_chunker {
    ll_regex_pool pool;
    token_test tests[MAX_ITEMS];
    int n_tests;
    int *logic;
    int n_logic, cap_logic;
    automaton rules[N_BASIC + N_PHRASE];
    int failed;
} chunker;

/* ------------------------------------------------------------------ */
/* Compilation                                                        */
/* ------------------------------------------------------------------ */

static void emit(chunker *c, int op) {
    if (c->n_logic == c->cap_logic) {
        int cap = c->cap_logic ? c->cap_logic * 2 : 256;
        int *p = (int *)realloc(c->logic, (size_t)cap * sizeof(int));
        if (!p) {
            c->failed = 1;
            return;
        }
        c->logic = p;
        c->cap_logic = cap;
    }
    c->logic[c->n_logic++] = op;
}

static int add_test(chunker *c, const char *text, size_t n) {
    static const struct {
        const char *name;
        test_kind kind;
        int ignore_case;
    } kinds[] = {{"string", TEST_WORD, 1},      {"regex", TEST_REGEX, 1}, {"regexCS", TEST_REGEX, 0},
                 {"chunk", TEST_CHUNK, 0},      {"pos", TEST_POS, 0},     {"posre", TEST_POS_REGEX, 0},
                 {"posregex", TEST_POS_REGEX, 0}};
    token_test t = {TEST_WORD, NULL, NULL, 0};
    const char *eq = (const char *)memchr(text, '=', n);
    const char *value = eq ? eq + 1 : text;
    size_t k = 0;
    while (eq && k < 7 && (strlen(kinds[k].name) != (size_t)(eq - text) || strncmp(kinds[k].name, text, (size_t)(eq - text)))) k++;
    if (k < 7) t.kind = kinds[k].kind;
    t.value = strndup(value, n - (size_t)(value - text));
    if (!t.value || k == 7 || c->n_tests == MAX_ITEMS) {
        c->failed = 1;
        free(t.value);
        return 0;
    }
    if (t.kind != TEST_WORD && t.kind != TEST_POS) {
        char err[128];
        if (ll_regex_compile(&c->pool, t.value, kinds[k].ignore_case, 1, &t.re, err, sizeof(err)) != 0) c->failed = 1;
    }
    for (int i = 0; i < c->n_tests; i++) {
        if (c->tests[i].kind != t.kind || strcmp(c->tests[i].value, t.value) != 0) continue;
        if (t.kind == TEST_REGEX) continue; /* may differ in case sensitivity */
        free(t.value);
        return i;
    }
    for (int i = 0; t.kind == TEST_CHUNK && t.re && i < 6; i++)
        if (ll_regex_match(t.re, chunk_names[i])) t.chunks |= 1u << i;
    c->tests[c->n_tests] = t;
    return c->n_tests++;
}

static void skip_spaces(const char **p, const char *end) {
    while (*p < end && **p == ' ') (*p)++;
}

static void parse_or(chunker *c, const char **p, const char *end);

static void parse_operand(chunker *c, const char **p, const char *end) {
    skip_spaces(p, end);
    if (*p < end && **p == '!') {
        (*p)++;
        parse_operand(c, p, end);
        emit(c, OP_NOT);
    } else if (*p < end && **p == '(') {
        (*p)++;
        parse_or(c, p, end);
        if (*p < end) (*p)++;
    } else {
        /* up to &, | or an unbalanced ")" */
        const char *start = *p;
        int depth = 0;
        for (; *p < end && **p != '&' && **p != '|'; (*p)++) {
            if (**p == '(') depth++;
            else if (**p == ')' && depth-- == 0) break;
        }
        size_t n = (size_t)(*p - start);
        while (n > 0 && start[n - 1] == ' ') n--;
        emit(c, add_test(c, start, n));
    }
    skip_spaces(p, end);
}

static void parse_and(chunker *c, const char **p, const char *end) {
    parse_operand(c, p, end);
    while (*p < end && **p == '&') {
        (*p)++;
        parse_operand(c, p, end);
        emit(c, OP_AND);
    }
}

static void parse_or(chunker *c, const char **p, const char *end) {
    parse_and(c, p, end);
    while (*p < end && **p == '|') {
        (*p)++;
        parse_and(c, p, end);
        emit(c, OP_OR);
    }
}

typedef struct {
    int nullable;
    uint64_t first, last;
} fragment;

static void connect(automaton *a, uint64_t from, uint64_t to) {
    for (int i = 0; i < a->n; i++)
        if (from >> i & 1) a->follow[i] |= to;
}

static fragment concat(automaton *a, fragment x, fragment y) {
    connect(a, x.last, y.first);
    return (fragment){x.nullable && y.nullable, x.first | (x.nullable ? y.first : 0),
                      y.last | (y.nullable ? x.last : 0)};
}

static fragment parse_sequence(chunker *c, automaton *a, const char **p);

static fragment parse_atom(chunker *c, automaton *a, const char **p) {
    fragment f = {1, 0, 0};
    if (**p == '(') {
        (*p)++;
        f = parse_sequence(c, a, p);
        if (**p == ')') (*p)++;
        else c->failed = 1;
        return f;
    }
    const char *end = **p == '<' ? strchr(*p, '>') : NULL;
    if (!end || a->n == MAX_POSITIONS) {
        c->failed = 1;
        *p += strlen(*p);
        return f;
    }
    const char *inner = *p + 1;
    a->logic[a->n] = c->n_logic;
    parse_or(c, &inner, end);
    emit(c, OP_END);
    f = (fragment){0, 1ull << a->n, 1ull << a->n};
    a->n++;
    *p = end + 1;
    return f;
}

static fragment parse_sequence(chunker *c, automaton *a, const char **p) {
    fragment all = {1, 0, 0};
    for (;;) {
        while (**p == ' ') (*p)++;
        if (!**p || **p == ')') return all;
        const char *start = *p;
        fragment f = parse_atom(c, a, p);
        while (**p == '|') {
            (*p)++;
            fragment g = parse_atom(c, a, p);
            f = (fragment){f.nullable || g.nullable, f.first | g.first, f.last | g.last};
        }
        for (; **p == '*' || **p == '+' || **p == '?'; (*p)++) {
            if (**p != '?') connect(a, f.last, f.first);
            if (**p != '+') f.nullable = 1;
        }
        if (strncmp(*p, "{0,", 3) == 0) {
            f.nullable = 1;
            for (int k = (*p)[3] - '0'; k > 1; k--) {
                const char *again = start;
                fragment g = parse_atom(c, a, &again);
                g.nullable = 1;
                f = concat(a, f, g);
            }
            *p += 5;
        }
        all = concat(a, all, f);
    }
}

static char *replace_all(const char *s, const char *from, const char *to) {
    size_t count = 0, nf = strlen(from), nt = strlen(to);
    for (const char *p = s; (p = strstr(p, from)); p += nf) count++;
    char *out = (char *)malloc(strlen(s) + count * nt + 1), *o = out;
    if (!out) return NULL;
    for (const char *p; (p = strstr(s, from)); s = p + nf) {
        memcpy(o, s, (size_t)(p - s));
        o += p - s;
        memcpy(o, to, nt);
        o += nt;
    }
    strcpy(o, s);
    return out;
}

static void compile_rule(chunker *c, automaton *a, const chunk_rule *rule) {
    a->rule = rule;
    char *s = replace_all(rule->expr, "<NP>", "<chunk=B-NP> <chunk=I-NP>*");
    char *t = s ? replace_all(s, "&prozent;", "Prozent|Kilo|Kilogramm|Gramm|Euro|Pfund") : NULL;
    if (t) {
        const char *p = t;
        fragment f = parse_sequence(c, a, &p);
        a->first = f.first;
        a->last = f.last;
        if (*p) c->failed = 1;
    } else {
        c->failed = 1;
    }
    free(s);
    free(t);
}

ll_german_chunker *ll_german_chunker_new(void) {
    chunker *c = (chunker *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    for (size_t i = 0; i < N_BASIC; i++) compile_rule(c, &c->rules[i], &basic_chunks[i]);
    for (size_t i = 0; i < N_PHRASE; i++) compile_rule(c, &c->rules[N_BASIC + i], &phrase_chunks[i]);
    if (!c->failed) return c;
    ll_german_chunker_free(c);
    return NULL;
}

void ll_german_chunker_free(ll_german_chunker *c) {
    if (!c) return;
    for (int i = 0; i < c->n_tests; i++) free(c->tests[i].value);
    free(c->logic);
    ll_regex_pool_free(&c->pool);
    free(c);
}

/* ------------------------------------------------------------------ */
/* Matching                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    const chunker *c;
    const ll_token *tokens;
    int n;
    unsigned char *chunks; /* CHUNK_* of every token */
    char *cache;           /* tests per token: 0 = not run, 1 = false, 2 = true */
} chunk_ctx;

static int run_test(const token_test *t, const ll_token *tok) {
    if (t->kind == TEST_WORD) return ll_utf8_equal_fold(tok->text, t->value);
    if (t->kind == TEST_REGEX) return ll_regex_match(t->re, tok->text);
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *pos = tok->readings[i].pos;
        if (pos && (t->kind == TEST_POS ? strstr(pos, t->value) != NULL : ll_regex_match(t->re, pos))) return 1;
    }
    return 0;
}

static int token_matches(const chunk_ctx *x, int logic, int token) {
    int stack[16], sp = 0;
    for (const int *op = x->c->logic + logic; *op != OP_END; op++) {
        if (*op == OP_NOT) {
            stack[sp - 1] = !stack[sp - 1];
        } else if (*op == OP_AND || *op == OP_OR) {
            sp--;
            stack[sp - 1] = *op == OP_AND ? stack[sp - 1] && stack[sp] : stack[sp - 1] || stack[sp];
        } else {
            const token_test *t = &x->c->tests[*op];
            if (t->kind == TEST_CHUNK) {
                stack[sp++] = (x->chunks[token] & t->chunks) != 0;
                continue;
            }
            char *known = &x->cache[token * x->c->n_tests + *op];
            if (!*known) *known = run_test(t, &x->tokens[token]) ? 2 : 1;
            stack[sp++] = *known == 2;
        }
    }
    return stack[0];
}

static int longest_match(const chunk_ctx *x, const automaton *a, int start) {
    int end = start;
    uint64_t now = a->first;
    for (int i = start; i < x->n && now; i++) {
        uint64_t next = 0;
        for (int p = 0; p < a->n; p++) {
            if (!(now >> p & 1) || !token_matches(x, a->logic[p], i)) continue;
            next |= a->follow[p];
            if (a->last >> p & 1) end = i + 1;
        }
        now = next;
    }
    return end;
}

/* Matches do not overlap, so the chunks behind the scan can change right away. */
static void apply_rule(const chunk_ctx *x, const automaton *a) {
    for (int start = 0; start < x->n;) {
        int end = longest_match(x, a, start);
        if (end == start) {
            start++;
            continue;
        }
        for (int i = start; i < end; i++) {
            unsigned tag = a->rule->phrase ? (unsigned)a->rule->phrase : i == start ? CHUNK_B_NP : CHUNK_I_NP;
            unsigned chunks = x->chunks[i];
            if (a->rule->overwrite) chunks &= ~(unsigned)(CHUNK_NPS | CHUNK_NPP | CHUNK_PP);
            if (!(chunks & tag)) chunks = (chunks | tag) & ~(unsigned)CHUNK_O;
            x->chunks[i] = (unsigned char)chunks;
        }
        start = end;
    }
}

int ll_german_chunk_sentence(ll_language *lang, ll_sentence *s) {
    const ll_german *g = ll_german_state(lang);
    if (!g || !g->chunker || s->n_tokens < 2) return 0;
    int n = (int)s->n_tokens - 1;
    chunk_ctx x = {g->chunker, s->tokens + 1, n, NULL, NULL};
    x.chunks = (unsigned char *)malloc((size_t)n);
    x.cache = (char *)calloc((size_t)n, (size_t)g->chunker->n_tests);
    if (x.chunks && x.cache) {
        memset(x.chunks, CHUNK_O, (size_t)n);
        for (size_t r = 0; r < N_BASIC + N_PHRASE; r++) apply_rule(&x, &g->chunker->rules[r]);
        for (int i = 0; i < n; i++) {
            ll_token *tok = &s->tokens[i + 1];
            for (size_t k = 0; k < tok->n_chunk_tags; k++) free(tok->chunk_tags[k]);
            tok->n_chunk_tags = 0;
            for (int k = 0; k < 6; k++)
                if (x.chunks[i] >> k & 1) ll_token_add_chunk(tok, chunk_names[k]);
        }
    }
    free(x.chunks);
    free(x.cache);
    return 0;
}
