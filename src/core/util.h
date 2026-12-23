#ifndef LL_UTIL_H
#define LL_UTIL_H

#include <stddef.h>
#include <stdio.h>

/* Reads a whole file into a malloc'd NUL-terminated buffer. Returns 0 on success. */
int ll_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz);
/* Thread-local bundle VFS overlay used by ll_read_file()/ll_pack_exists(). */
int ll_vfs_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz);
int ll_vfs_exists(const char *path);
/* Creates an empty file in the temporary directory, stores its path and returns
 * its descriptor, or -1. */
int ll_temp_file(const char *prefix, char *path, size_t size);
void ll_set_error(char *err, size_t errsz, const char *fmt, ...);

/* Growing string. An append that fails returns -1 and makes ll_sbuf_take()
 * return NULL, so that a series of them needs only one check. */
typedef struct ll_sbuf {
    char *data; /* NUL-terminated after the first append */
    size_t len, cap;
    int failed;
} ll_sbuf;

int ll_sbuf_reserve(ll_sbuf *b, size_t extra);
int ll_sbuf_append_n(ll_sbuf *b, const char *s, size_t n);
int ll_sbuf_append(ll_sbuf *b, const char *s);
/* The string, which the caller frees; "" if nothing was appended. */
char *ll_sbuf_take(ll_sbuf *b);

/* Simple string -> void* hash map (open addressing, keys copied). */
typedef struct ll_map_entry {
    char *key;
    void *value;
    int used;
} ll_map_entry;

typedef struct ll_strmap {
    ll_map_entry *entries;
    size_t cap; /* power of two, or 0 */
    size_t n;
} ll_strmap;

void ll_strmap_init(ll_strmap *m);
void ll_strmap_free(ll_strmap *m, void (*free_value)(void *));
int ll_strmap_put(ll_strmap *m, const char *key, void *value, void (*free_value)(void *));
void *ll_strmap_get(const ll_strmap *m, const char *key);
int ll_strmap_remove(ll_strmap *m, const char *key);

#endif
