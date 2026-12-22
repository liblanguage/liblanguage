#ifndef LL_FSA_H
#define LL_FSA_H

#include <stddef.h>
#include <stdint.h>

typedef struct ll_fsa {
    uint8_t *data;
    size_t len;
    const uint8_t *arcs;
    size_t arcs_len;
    const uint8_t *label_mapping;
    size_t label_mapping_len;
    int has_numbers;
    int version; /* 0xc6 (CFSA2), 0xc5 (CFSA) or 5 (FSA5) */
    size_t node_data_length; /* FSA5/CFSA NUMBERS node header size */
    size_t gtl; /* FSA5/CFSA goto length */
    size_t root;
} ll_fsa;

typedef struct ll_bytes {
    uint8_t *data;
    size_t len;
} ll_bytes;

typedef struct ll_bytes_vec {
    ll_bytes *items;
    size_t n;
    size_t cap;
} ll_bytes_vec;

void ll_bytes_vec_free(ll_bytes_vec *v);

/* Loads a CFSA2, CFSA or FSA5 .dict file. Returns 0 on success, -1 on error. */
int ll_fsa_load(const char *path, ll_fsa *out, char *err, size_t errsz);
void ll_fsa_free(ll_fsa *f);

/* Returns encoded tails stored after prefix + sep. Caller frees with ll_bytes_vec_free. */
int ll_fsa_lookup_encoded_sep(const ll_fsa *f, const char *prefix, char sep, ll_bytes_vec *out);
/* Same as above using the default '_' separator (Spanish dictionaries). */
int ll_fsa_lookup_encoded(const ll_fsa *f, const char *prefix, ll_bytes_vec *out);

/* Low-level arc traversal (mirrors Morfologik FSA). */
size_t ll_fsa_root(const ll_fsa *f);
size_t ll_fsa_first_arc(const ll_fsa *f, size_t node);
size_t ll_fsa_next_arc(const ll_fsa *f, size_t arc);
uint8_t ll_fsa_arc_label(const ll_fsa *f, size_t arc);
int ll_fsa_arc_final(const ll_fsa *f, size_t arc);
int ll_fsa_arc_terminal(const ll_fsa *f, size_t arc);
size_t ll_fsa_end_node(const ll_fsa *f, size_t arc);
size_t ll_fsa_get_arc(const ll_fsa *f, size_t node, uint8_t label);

#endif
