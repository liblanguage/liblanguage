#ifndef LL_DICT_H
#define LL_DICT_H

#include "core/fsa.h"
#include "core/regex.h"
#include "core/util.h"

#include <stddef.h>

struct ll_token;
struct ll_match_ref;

typedef struct ll_strvec {
    char **items;
    size_t n;
    size_t cap;
} ll_strvec;

void ll_strvec_free(ll_strvec *v);
int ll_strvec_push(ll_strvec *v, const char *s);
int ll_strvec_push_owned(ll_strvec *v, char *s);
void ll_strvec_sort_unique(ll_strvec *v);

typedef struct ll_morph_entry {
    char *stem;
    char *tag;
} ll_morph_entry;

typedef struct ll_morph_entries {
    ll_morph_entry *items;
    size_t n;
    size_t cap;
} ll_morph_entries;

void ll_morph_entries_free(ll_morph_entries *e);

#define LL_DICT_ENCODER_SUFFIX 0
#define LL_DICT_ENCODER_PREFIX 1

typedef struct ll_morph_dict {
    ll_fsa fsa;
    int frequency_included;
    int encoding_iso8859_15;
    int encoder;
    char separator;
} ll_morph_dict;

int ll_morph_dict_load(const char *dict_path, const char *info_path, ll_morph_dict *out,
                       char *err, size_t errsz);
void ll_morph_dict_free(ll_morph_dict *d);
int ll_morph_lookup(const ll_morph_dict *d, const char *word, ll_morph_entries *out);

typedef struct ll_synth_dict {
    ll_fsa fsa;
    char **tags;
    size_t n_tags;
    int encoding_iso8859_15;
    int encoder;
    char separator;
    int (*special_synth)(const struct ll_synth_dict *d, const struct ll_token *tok,
                         const struct ll_match_ref *ref, ll_strvec *out);
    void (*special_filter)(const struct ll_synth_dict *d, ll_strvec *out);
    void (*special_free)(struct ll_synth_dict *d);
    /* Drops unwanted forms from out[from...] after every dictionary lookup. */
    void (*filter_lookup)(const struct ll_synth_dict *d, const char *lemma, ll_strvec *out, size_t from);
    /* Adjusts the result of ll_synth_forms(), which starts at out[from]. */
    void (*finish_forms)(const struct ll_synth_dict *d, const char *lemma, const char *tag, int is_regex,
                         ll_strvec *out, size_t from);
    /* Synthesizer.getTargetPosTag(): index of the tag to use out of n > 0; the last one by default. */
    size_t (*pick_tag)(const char *const *tags, size_t n);
    void *special_data;
    ll_strmap manual_add;    /* key "lemma|tag" -> ll_strvec* of forms */
    ll_strmap manual_remove; /* key "lemma|tag" -> ll_strvec* of forms */
    int manual_initialized;
} ll_synth_dict;

int ll_synth_dict_load(const char *dict_path, const char *info_path, const char *tags_path,
                       ll_synth_dict *out, char *err, size_t errsz);
void ll_synth_dict_free(ll_synth_dict *d);
int ll_synth_lookup(const ll_synth_dict *d, const char *lemma, const char *tag, ll_strvec *out);
/* The tags the dictionary has forms of lemma for (manual entries not included). */
int ll_synth_lemma_tags(const ll_synth_dict *d, const char *lemma, ll_strvec *tags);
int ll_synth_lookup_regex(const ll_synth_dict *d, const char *lemma, const ll_regex *tag_re,
                          ll_strvec *out);
/* Synthesizer.synthesize(): forms of a lemma for a tag or a tag regex. The
 * raw variant skips the finish_forms hook. */
void ll_synth_forms(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex, ll_strvec *out);
void ll_synth_forms_raw(const ll_synth_dict *d, const char *lemma, const char *tag, int is_regex,
                        ll_strvec *out);
int ll_synth_load_manual(ll_synth_dict *d, const char *added_path, const char *removed_path,
                         const char *do_not_synthesize_path);

#endif
