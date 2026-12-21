#ifndef LL_UTIL_H
#define LL_UTIL_H

#include <stddef.h>
#include <stdio.h>

/* Reads a whole file into a malloc'd NUL-terminated buffer. Returns 0 on success. */
int ll_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz);
/* Thread-local bundle VFS overlay used by ll_read_file()/ll_pack_exists(). */
int ll_vfs_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz);
int ll_vfs_exists(const char *path);
void ll_set_error(char *err, size_t errsz, const char *fmt, ...);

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
