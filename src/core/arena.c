#include "core/arena.h"

#include <stdlib.h>
#include <string.h>

#define LL_ARENA_BLOCK_MIN 65536

void ll_arena_init(ll_arena *a) { a->head = NULL; }

void ll_arena_free(ll_arena *a) {
    ll_arena_block *b = a->head;
    while (b) {
        ll_arena_block *next = b->next;
        free(b);
        b = next;
    }
    a->head = NULL;
}

static ll_arena_block *arena_new_block(size_t need) {
    size_t cap = LL_ARENA_BLOCK_MIN;
    if (need > cap) cap = need;
    ll_arena_block *b = (ll_arena_block *)malloc(sizeof(ll_arena_block) + cap);
    if (!b) return NULL;
    b->next = NULL;
    b->used = 0;
    b->cap = cap;
    return b;
}

void *ll_arena_alloc(ll_arena *a, size_t size) {
    if (size == 0) size = 1;
    /* align to 16 bytes */
    size_t aligned = (size + 15u) & ~(size_t)15u;
    ll_arena_block *b = a->head;
    if (!b || b->used + aligned > b->cap) {
        ll_arena_block *nb = arena_new_block(aligned);
        if (!nb) return NULL;
        nb->next = a->head;
        a->head = nb;
        b = nb;
    }
    void *p = b->data + b->used;
    b->used += aligned;
    memset(p, 0, size);
    return p;
}

void *ll_arena_calloc(ll_arena *a, size_t size) { return ll_arena_alloc(a, size); }

char *ll_arena_strdup(ll_arena *a, const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *p = (char *)ll_arena_alloc(a, n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

char *ll_arena_strndup(ll_arena *a, const char *s, size_t n) {
    if (!s) return NULL;
    char *p = (char *)ll_arena_alloc(a, n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void *ll_arena_grow(ll_arena *a, const void *old, size_t oldsz, size_t newsz) {
    void *p = ll_arena_alloc(a, newsz);
    if (!p) return NULL;
    if (old && oldsz > 0) memcpy(p, old, oldsz < newsz ? oldsz : newsz);
    return p;
}
