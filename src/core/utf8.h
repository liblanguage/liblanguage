#ifndef LL_UTF8_H
#define LL_UTF8_H

#include <stddef.h>
#include <stdint.h>

/* Validate n bytes of strict UTF-8 (no overlongs, surrogates or >U+10FFFF). */
int ll_utf8_validate(const char *s, size_t n);
/* Decode one UTF-8 rune at s (NUL-terminated). Returns bytes consumed (>=1). */
size_t ll_utf8_decode(const char *s, uint32_t *cp);
/* Encode rune into buf (at least 4 bytes). Returns bytes written. */
size_t ll_utf8_encode(uint32_t cp, char *buf);
/* Number of Unicode code points in a NUL-terminated UTF-8 string. */
size_t ll_utf8_len(const char *s);
/* Number of code points in n bytes. */
size_t ll_utf8_len_n(const char *s, size_t n);

/* Newly allocated lowercase/uppercase/folded strings (caller frees). */
char *ll_utf8_tolower(const char *s);
char *ll_utf8_toupper(const char *s);
char *ll_utf8_casefold(const char *s);
char *ll_utf8_upper_first(const char *s);
char *ll_utf8_lower_first(const char *s);
int ll_utf8_equal_fold(const char *a, const char *b);

int ll_utf8_is_upper(uint32_t cp);
int ll_utf8_is_lower(uint32_t cp);
int ll_utf8_is_letter(uint32_t cp);
int ll_utf8_is_digit(uint32_t cp);
int ll_utf8_is_space(uint32_t cp);
int ll_utf8_is_punctuation(uint32_t cp);
int ll_utf8_is_symbol(uint32_t cp);

int ll_is_all_uppercase(const char *s);
int ll_is_capitalized_word(const char *s);
int ll_is_mixed_case_word(const char *s);
int ll_is_not_all_lowercase(const char *s);
int ll_starts_with_uppercase(const char *s);

#endif
