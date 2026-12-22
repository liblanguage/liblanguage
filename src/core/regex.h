#ifndef LL_REGEX_H
#define LL_REGEX_H

#include <stddef.h>
#include <stdint.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

typedef struct ll_regex {
    pcre2_code *code;
    struct ll_regex *next; /* LL_REGEX_SPLIT: the alternatives after these ones */
    uint32_t capture_count;
    void *fast; /* optional fast matcher for simple full-match patterns */
    int jit;
} ll_regex;

typedef struct ll_regex_pool {
    ll_regex **items;
    size_t n;
    size_t cap;
} ll_regex_pool;

void ll_regex_pool_free(ll_regex_pool *pool);

/* Compiles a Java-syntax regex. full_match=1 anchors the whole string
 * (\A(?:...)\z, like Java Matcher.matches()). */
#define LL_REGEX_ASCII_BOUNDARY 1u
/* A pattern over PCRE2's size limit is compiled as a chain of patterns, each
 * with some of its alternatives. Only ll_regex_search() follows the chain. */
#define LL_REGEX_SPLIT 2u
int ll_regex_compile(ll_regex_pool *pool, const char *pattern, int case_insensitive,
                     int full_match, ll_regex **out, char *err, size_t errsz);
int ll_regex_compile_flags(ll_regex_pool *pool, const char *pattern, int case_insensitive,
                           int full_match, unsigned flags, ll_regex **out, char *err,
                           size_t errsz);
int ll_regex_match(const ll_regex *re, const char *s);
/* Leftmost match at or after pos (Matcher.find()); returns pcre2_match()'s code.
 * md must come from re->code. */
int ll_regex_search(const ll_regex *re, const char *s, size_t len, size_t pos, pcre2_match_data *md);
/* If re is a simple full-match literal alternation, returns the literal
 * branches (malloc'd array of malloc'd strings). Returns 0 on success and
 * sets out/out_n (possibly 0), or -1 if not a literal alternation. */
int ll_regex_literal_alternatives(const ll_regex *re, char ***out, size_t *out_n);
void ll_regex_literal_alternatives_free(char **items, size_t n);
/* Java Matcher.replaceAll semantics. Returns a malloc'd string. */
char *ll_regex_replace_all(const ll_regex *re, const char *src, const char *repl);
/* Java Matcher.replaceFirst semantics. Returns a malloc'd string. */
char *ll_regex_replace_first(const ll_regex *re, const char *src, const char *repl);

#endif
