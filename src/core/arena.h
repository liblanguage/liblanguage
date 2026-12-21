#ifndef LL_ARENA_H
#define LL_ARENA_H

#include <stddef.h>

typedef struct ll_arena_block {
    struct ll_arena_block *next;
    size_t used;
    size_t cap;
    unsigned char data[];
} ll_arena_block;

typedef struct ll_arena {
    ll_arena_block *head;
} ll_arena;

void ll_arena_init(ll_arena *a);
void ll_arena_free(ll_arena *a);
void *ll_arena_alloc(ll_arena *a, size_t size);
void *ll_arena_calloc(ll_arena *a, size_t size);
char *ll_arena_strdup(ll_arena *a, const char *s);
char *ll_arena_strndup(ll_arena *a, const char *s, size_t n);
/* Copies old data into a new arena buffer of newsz bytes (old remains in arena). */
void *ll_arena_grow(ll_arena *a, const void *old, size_t oldsz, size_t newsz);

#endif
