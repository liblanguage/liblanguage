#include "core/internal.h"
#include "core/arena.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *join_path(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static int read_host_file(const char *path, unsigned char **out, size_t *out_len);

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void usage(FILE *out) {
    fprintf(out,
            "usage:\n"
            "  ll-data compile <data-dir> [--out <dir>]\n"
            "  ll-data grammar <grammar.xml> <out.pack> [--entities FILE] [--extra FILE]...\n"
            "  ll-data disambig <disambiguation.xml> <out.pack> [--entities FILE] [--global FILE]\n"
            "  ll-data info <pack>\n"
            "  ll-data bundle <data-dir> <out.llpack> [--compress] [--no-compile]\n"
            "        [--manifest FILE] [--language CODE] [--license TEXT]\n"
            "        [--provenance TEXT] [--source TEXT]\n"
            "  ll-data bundle-info <bundle.llpack>\n");
}

static const char *kind_name(uint32_t kind) {
    if (kind == LL_PACK_KIND_GRAMMAR) return "grammar";
    if (kind == LL_PACK_KIND_DISAMBIG) return "disambiguation";
    return "unknown";
}

static int cmd_info(const char *path) {
    uint32_t version = 0, kind = 0, payload = 0;
    char err[512] = {0};
    if (ll_pack_get_info(path, &version, &kind, &payload, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s: %s\n", path, err[0] ? err : "invalid pack");
        return 1;
    }
    printf("file: %s\nversion: %u\nkind: %s (%u)\npayload_size: %u\n",
           path, version, kind_name(kind), kind, payload);
    return 0;
}

static int cmd_grammar(int argc, char **argv) {
    const char *xml = NULL, *out = NULL, *entities = NULL;
    const char *extras[8];
    int n_extras = 0;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--entities") == 0 && i + 1 < argc) entities = argv[++i];
        else if (strcmp(argv[i], "--extra") == 0 && i + 1 < argc) {
            if (n_extras >= (int)(sizeof(extras) / sizeof(extras[0]))) {
                fprintf(stderr, "ll-data: too many --extra files\n");
                return 1;
            }
            extras[n_extras++] = argv[++i];
        } else if (!xml) xml = argv[i];
        else if (!out) out = argv[i];
        else {
            fprintf(stderr, "ll-data: unexpected argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (!xml || !out) {
        usage(stderr);
        return 1;
    }
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[512] = {0};
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &arena;
    ctx.regex_pool = &pool;
    ctx.err = err;
    ctx.errsz = sizeof(err);
    ll_grammar g;
    memset(&g, 0, sizeof(g));
    int rc = 1;
    if (ll_grammar_load(&g, &ctx, xml, entities) != 0) {
        fprintf(stderr, "ll-data: %s\n", err[0] ? err : "grammar load failed");
        goto done;
    }
    for (int i = 0; i < n_extras; i++) {
        if (ll_grammar_load_extra(&g, &ctx, extras[i], entities) != 0) {
            fprintf(stderr, "ll-data: %s\n", err[0] ? err : "extra grammar load failed");
            goto done;
        }
    }
    if (ll_pack_write_grammar(out, &g, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s\n", err[0] ? err : "grammar pack write failed");
        goto done;
    }
    uint32_t version = 0, kind = 0, payload = 0;
    if (ll_pack_get_info(out, &version, &kind, &payload, err, sizeof(err)) == 0)
        printf("%s: %zu rules, %u payload bytes (v%u)\n", out, g.n_rules, payload, version);
    else
        printf("%s: %zu rules\n", out, g.n_rules);
    rc = 0;
done:
    ll_grammar_free(&g);
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
    return rc;
}

static int cmd_disambig(int argc, char **argv) {
    const char *xml = NULL, *out = NULL, *entities = NULL, *global = NULL;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--entities") == 0 && i + 1 < argc) entities = argv[++i];
        else if (strcmp(argv[i], "--global") == 0 && i + 1 < argc) global = argv[++i];
        else if (!xml) xml = argv[i];
        else if (!out) out = argv[i];
        else {
            fprintf(stderr, "ll-data: unexpected argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (!xml || !out) {
        usage(stderr);
        return 1;
    }
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[512] = {0};
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &arena;
    ctx.regex_pool = &pool;
    ctx.err = err;
    ctx.errsz = sizeof(err);
    ll_disambiguator d;
    memset(&d, 0, sizeof(d));
    int rc = 1;
    if (ll_disambiguator_load(&d, &ctx, xml, entities, global, NULL, NULL, 0, 0) != 0) {
        fprintf(stderr, "ll-data: %s\n", err[0] ? err : "disambiguation load failed");
        goto done;
    }
    if (ll_pack_write_disambiguator(out, &d, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s\n", err[0] ? err : "disambiguation pack write failed");
        goto done;
    }
    uint32_t version = 0, kind = 0, payload = 0;
    if (ll_pack_get_info(out, &version, &kind, &payload, err, sizeof(err)) == 0)
        printf("%s: %zu rules, %u payload bytes (v%u)\n", out, d.n_rules, payload, version);
    else
        printf("%s: %zu rules\n", out, d.n_rules);
    rc = 0;
done:
    ll_disambiguator_free(&d);
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
    return rc;
}

static int cmd_compile(int argc, char **argv) {
    const char *dir = NULL, *out_dir = NULL;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_dir = argv[++i];
        else if (!dir) dir = argv[i];
        else {
            fprintf(stderr, "ll-data: unexpected argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (!dir) {
        usage(stderr);
        return 1;
    }
    if (!out_dir) out_dir = dir;
    if (strcmp(out_dir, dir) != 0) {
        struct stat st;
        if (stat(out_dir, &st) != 0) {
            if (mkdir(out_dir, 0755) != 0 && errno != EEXIST) {
                fprintf(stderr, "ll-data: cannot create output directory %s: %s\n", out_dir, strerror(errno));
                return 1;
            }
        }
    }
    char *p_grammar = join_path(dir, "grammar.xml");
    char *p_extra = join_path(dir, "grammar-typography.xml");
    char *p_extension = join_path(dir, "grammar-extension.xml");
    char *p_fixes = join_path(dir, "grammar-fixes.xml");
    char *p_style = join_path(dir, "style.xml");
    char *p_entities = join_path(dir, "entities.ent");
    char *p_disambig = join_path(dir, "disambiguation.xml");
    char *p_global = join_path(dir, "disambiguation-global.xml");
    char *o_grammar = join_path(out_dir, "grammar.pack");
    char *o_style = join_path(out_dir, "style.pack");
    char *o_disambig = join_path(out_dir, "disambiguation.pack");
    int rc = 1;
    if (!p_grammar || !p_extra || !p_extension || !p_fixes || !p_style || !p_entities || !p_disambig || !p_global ||
        !o_grammar || !o_style || !o_disambig) {
        fprintf(stderr, "ll-data: out of memory\n");
        goto done;
    }
    if (!file_exists(p_grammar)) {
        fprintf(stderr, "ll-data: %s: grammar.xml not found\n", dir);
        goto done;
    }
    {
        int g_argc = 0;
        char *g_argv[14];
        g_argv[g_argc++] = p_grammar;
        g_argv[g_argc++] = o_grammar;
        if (file_exists(p_entities)) {
            g_argv[g_argc++] = (char *)"--entities";
            g_argv[g_argc++] = p_entities;
        }
        if (file_exists(p_extra)) {
            g_argv[g_argc++] = (char *)"--extra";
            g_argv[g_argc++] = p_extra;
        }
        if (file_exists(p_extension)) {
            g_argv[g_argc++] = (char *)"--extra";
            g_argv[g_argc++] = p_extension;
        }
        if (file_exists(p_fixes)) {
            g_argv[g_argc++] = (char *)"--extra";
            g_argv[g_argc++] = p_fixes;
        }
        if (cmd_grammar(g_argc, g_argv) != 0) goto done;
    }
    if (file_exists(p_style)) {
        char *s_args[3] = { p_style, o_style, NULL };
        if (cmd_grammar(2, s_args) != 0) goto done;
    }
    if (file_exists(p_disambig)) {
        int d_argc = 0;
        char *d_argv[8];
        d_argv[d_argc++] = p_disambig;
        d_argv[d_argc++] = o_disambig;
        if (file_exists(p_entities)) {
            d_argv[d_argc++] = (char *)"--entities";
            d_argv[d_argc++] = p_entities;
        }
        if (file_exists(p_global)) {
            d_argv[d_argc++] = (char *)"--global";
            d_argv[d_argc++] = p_global;
        }
        if (cmd_disambig(d_argc, d_argv) != 0) goto done;
    }
    /* Compile variant-specific grammar/style XML files (e.g. en-US/, en-GB/). */
    {
        DIR *dp = opendir(dir);
        if (dp) {
            struct dirent *de;
            while ((de = readdir(dp)) != NULL) {
                if (de->d_name[0] == '.') continue;
                char *sub_in = join_path(dir, de->d_name);
                char *sub_out = join_path(out_dir, de->d_name);
                struct stat st;
                if (!sub_in || !sub_out || stat(sub_in, &st) != 0 || !S_ISDIR(st.st_mode)) {
                    free(sub_in);
                    free(sub_out);
                    continue;
                }
                char *v_grammar = join_path(sub_in, "grammar.xml");
                char *v_style = join_path(sub_in, "style.xml");
                int has_g = v_grammar && file_exists(v_grammar);
                int has_s = v_style && file_exists(v_style);
                if (has_g || has_s) {
                    if (mkdir(sub_out, 0755) != 0 && errno != EEXIST) {
                        fprintf(stderr, "ll-data: cannot create output directory %s: %s\n",
                                sub_out, strerror(errno));
                        free(v_grammar); free(v_style); free(sub_in); free(sub_out);
                        closedir(dp);
                        goto done;
                    }
                    if (has_g) {
                        char *o = join_path(sub_out, "grammar.pack");
                        char *args[3] = { v_grammar, o, NULL };
                        int brc = (o && cmd_grammar(2, args) == 0) ? 0 : 1;
                        free(o);
                        if (brc != 0) { free(v_grammar); free(v_style); free(sub_in); free(sub_out); closedir(dp); goto done; }
                    }
                    if (has_s) {
                        char *o = join_path(sub_out, "style.pack");
                        char *args[3] = { v_style, o, NULL };
                        int brc = (o && cmd_grammar(2, args) == 0) ? 0 : 1;
                        free(o);
                        if (brc != 0) { free(v_grammar); free(v_style); free(sub_in); free(sub_out); closedir(dp); goto done; }
                    }
                }
                free(v_grammar);
                free(v_style);
                free(sub_in);
                free(sub_out);
            }
            closedir(dp);
        }
    }
    rc = 0;
done:
    free(p_grammar);
    free(p_extra);
    free(p_extension);
    free(p_fixes);
    free(p_style);
    free(p_entities);
    free(p_disambig);
    free(p_global);
    free(o_grammar);
    free(o_style);
    free(o_disambig);
    return rc;
}


typedef struct {
    char *name;
    unsigned char *data;
    size_t size;
} bundle_item;

typedef struct {
    char *data;
    size_t len, cap;
} jsbuf;

static int js_reserve(jsbuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t nc = b->cap ? b->cap * 2 : 512;
    while (nc < b->len + extra + 1) nc *= 2;
    char *nd = (char *)realloc(b->data, nc);
    if (!nd) return -1;
    b->data = nd;
    b->cap = nc;
    return 0;
}

static int js_add_n(jsbuf *b, const char *s, size_t n) {
    if (js_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int js_add(jsbuf *b, const char *s) { return js_add_n(b, s, strlen(s)); }

static int js_add_json_string(jsbuf *b, const char *s) {
    if (js_add(b, "\"") != 0) return -1;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        switch (*p) {
            case '"': if (js_add(b, "\\\"") != 0) return -1; break;
            case '\\': if (js_add(b, "\\\\") != 0) return -1; break;
            case '\n': if (js_add(b, "\\n") != 0) return -1; break;
            case '\r': if (js_add(b, "\\r") != 0) return -1; break;
            case '\t': if (js_add(b, "\\t") != 0) return -1; break;
            default:
                if (*p < 0x20) {
                    char tmp[8];
                    snprintf(tmp, sizeof(tmp), "\\u%04x", *p);
                    if (js_add(b, tmp) != 0) return -1;
                } else {
                    if (js_add_n(b, (const char *)p, 1) != 0) return -1;
                }
        }
    }
    return js_add(b, "\"");
}

static uint32_t bundle_fnv1a(const unsigned char *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static int read_host_file(const char *path, unsigned char **out, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return -1; }
    rewind(f);
    unsigned char *buf = (unsigned char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return -1; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return -1; }
    buf[got] = 0;
    *out = buf;
    if (out_len) *out_len = got;
    return 0;
}

static int bundle_item_cmp(const void *a, const void *b) {
    const bundle_item *x = (const bundle_item *)a;
    const bundle_item *y = (const bundle_item *)b;
    return strcmp(x->name, y->name);
}

static int bundle_items_push(bundle_item **items, size_t *n, size_t *cap,
                             char *name, unsigned char *data, size_t size) {
    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 32;
        bundle_item *ni = (bundle_item *)realloc(*items, nc * sizeof(bundle_item));
        if (!ni) { free(name); free(data); return -1; }
        *items = ni;
        *cap = nc;
    }
    (*items)[*n].name = name;
    (*items)[*n].data = data;
    (*items)[*n].size = size;
    (*n)++;
    return 0;
}

static void bundle_items_free(bundle_item *items, size_t n) {
    for (size_t i = 0; i < n; i++) {
        free(items[i].name);
        free(items[i].data);
    }
    free(items);
}

static bundle_item *bundle_find(bundle_item *items, size_t n, const char *name) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(items[i].name, name) == 0) return &items[i];
    return NULL;
}

static int bundle_remove(bundle_item *items, size_t *n, const char *name) {
    for (size_t i = 0; i < *n; i++) {
        if (strcmp(items[i].name, name) == 0) {
            free(items[i].name);
            free(items[i].data);
            memmove(&items[i], &items[i + 1], (*n - i - 1) * sizeof(bundle_item));
            (*n)--;
            return 1;
        }
    }
    return 0;
}

static int walk_bundle_dir(const char *root, const char *rel, bundle_item **items,
                           size_t *n, size_t *cap, const char *skip_full) {
    char *dirpath = rel && *rel ? join_path(root, rel) : strdup(root);
    if (!dirpath) return -1;
    DIR *d = opendir(dirpath);
    if (!d) { free(dirpath); return -1; }
    int rc = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (strcmp(e->d_name, "manifest.json") == 0) continue;
        char *full = join_path(dirpath, e->d_name);
        if (!full) { rc = -1; break; }
        if (skip_full && strcmp(full, skip_full) == 0) { free(full); continue; }
        char *name = rel && *rel ? join_path(rel, e->d_name) : strdup(e->d_name);
        if (!name) { free(full); rc = -1; break; }
        struct stat st;
        if (stat(full, &st) != 0) { free(full); free(name); continue; }
        if (S_ISDIR(st.st_mode)) {
            if (walk_bundle_dir(root, name, items, n, cap, skip_full) != 0) rc = -1;
            free(full);
            free(name);
            if (rc != 0) break;
        } else if (S_ISREG(st.st_mode)) {
            unsigned char *data = NULL;
            size_t size = 0;
            if (read_host_file(full, &data, &size) != 0) {
                free(full); free(name); rc = -1; break;
            }
            if (bundle_items_push(items, n, cap, name, data, size) != 0) {
                free(full); rc = -1; break;
            }
            free(full);
        } else {
            free(full);
            free(name);
        }
    }
    closedir(d);
    free(dirpath);
    return rc;
}

static int make_grammar_xml_pack_bytes(const char *xml_path, unsigned char **out,
                                       size_t *out_len) {
    char tmpl[] = "/tmp/ll-data-extra-XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    close(fd);
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[512] = {0};
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &arena;
    ctx.regex_pool = &pool;
    ctx.err = err;
    ctx.errsz = sizeof(err);
    ll_grammar g;
    memset(&g, 0, sizeof(g));
    int rc = -1;
    if (ll_grammar_load(&g, &ctx, xml_path, NULL) != 0) {
        fprintf(stderr, "ll-data: %s: %s\n", xml_path, err[0] ? err : "grammar load failed");
        goto done;
    }
    if (ll_pack_write_grammar(tmpl, &g, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s: %s\n", xml_path, err[0] ? err : "grammar pack write failed");
        ll_grammar_free(&g);
        goto done;
    }
    ll_grammar_free(&g);
    if (read_host_file(tmpl, out, out_len) == 0) rc = 0;
done:
    unlink(tmpl);
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
    return rc;
}

static int make_pack_bytes(const char *data_dir, int grammar_kind,
                           unsigned char **out, size_t *out_len) {
    char tmpl[] = "/tmp/ll-data-bundle-XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    close(fd);
    char *p_grammar = join_path(data_dir, "grammar.xml");
    char *p_extra = join_path(data_dir, "grammar-typography.xml");
    char *p_extension = join_path(data_dir, "grammar-extension.xml");
    char *p_fixes = join_path(data_dir, "grammar-fixes.xml");
    char *p_entities = join_path(data_dir, "entities.ent");
    char *p_disambig = join_path(data_dir, "disambiguation.xml");
    char *p_global = join_path(data_dir, "disambiguation-global.xml");
    ll_arena arena;
    ll_arena_init(&arena);
    ll_regex_pool pool = {0};
    char err[512] = {0};
    ll_parse_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = &arena;
    ctx.regex_pool = &pool;
    ctx.err = err;
    ctx.errsz = sizeof(err);
    int rc = -1;
    if (grammar_kind) {
        ll_grammar g;
        memset(&g, 0, sizeof(g));
        const char *entities = file_exists(p_entities) ? p_entities : NULL;
        if (ll_grammar_load(&g, &ctx, p_grammar, entities) != 0) {
            fprintf(stderr, "ll-data: %s\n", err[0] ? err : "grammar load failed");
            goto done;
        }
        const char *extras[3];
        int n_extras = 0;
        if (file_exists(p_extra)) extras[n_extras++] = p_extra;
        if (file_exists(p_extension)) extras[n_extras++] = p_extension;
        if (file_exists(p_fixes)) extras[n_extras++] = p_fixes;
        for (int i = 0; i < n_extras; i++) {
            if (ll_grammar_load_extra(&g, &ctx, extras[i], entities) != 0) {
                fprintf(stderr, "ll-data: %s\n", err[0] ? err : "extra grammar load failed");
                ll_grammar_free(&g);
                goto done;
            }
        }
        if (ll_pack_write_grammar(tmpl, &g, err, sizeof(err)) != 0) {
            fprintf(stderr, "ll-data: %s\n", err[0] ? err : "grammar pack write failed");
            ll_grammar_free(&g);
            goto done;
        }
        ll_grammar_free(&g);
    } else {
        ll_disambiguator d;
        memset(&d, 0, sizeof(d));
        const char *entities = file_exists(p_entities) ? p_entities : NULL;
        const char *global = file_exists(p_global) ? p_global : NULL;
        if (ll_disambiguator_load(&d, &ctx, p_disambig, entities, global, NULL, NULL, 0, 0) != 0) {
            fprintf(stderr, "ll-data: %s\n", err[0] ? err : "disambiguation load failed");
            goto done;
        }
        if (ll_pack_write_disambiguator(tmpl, &d, err, sizeof(err)) != 0) {
            fprintf(stderr, "ll-data: %s\n", err[0] ? err : "disambiguation pack write failed");
            ll_disambiguator_free(&d);
            goto done;
        }
        ll_disambiguator_free(&d);
    }
    if (read_host_file(tmpl, out, out_len) == 0) rc = 0;
done:
    unlink(tmpl);
    ll_regex_pool_free(&pool);
    ll_arena_free(&arena);
    free(p_grammar);
    free(p_extra);
    free(p_extension);
    free(p_fixes);
    free(p_entities);
    free(p_disambig);
    free(p_global);
    return rc;
}

static char *build_auto_manifest(bundle_item *items, size_t n, const char *language,
                                 const char *license, const char *provenance,
                                 const char *source, int compress) {
    jsbuf b = {0};
    if (js_add(&b, "{\n  \"format\": \"liblanguage-bundle\",\n  \"format_version\": 1,\n"
                   "  \"generated_by\": \"ll-data\",\n") != 0) goto fail;
    if (language) {
        if (js_add(&b, "  \"language\": ") != 0 || js_add_json_string(&b, language) != 0 ||
            js_add(&b, ",\n") != 0) goto fail;
    }
    if (license) {
        if (js_add(&b, "  \"license\": ") != 0 || js_add_json_string(&b, license) != 0 ||
            js_add(&b, ",\n") != 0) goto fail;
    }
    if (provenance) {
        if (js_add(&b, "  \"provenance\": ") != 0 || js_add_json_string(&b, provenance) != 0 ||
            js_add(&b, ",\n") != 0) goto fail;
    }
    if (source) {
        if (js_add(&b, "  \"source\": ") != 0 || js_add_json_string(&b, source) != 0 ||
            js_add(&b, ",\n") != 0) goto fail;
    }
    if (js_add(&b, compress ? "  \"compression\": \"zlib\",\n" : "  \"compression\": \"none\",\n") != 0) goto fail;
    if (js_add(&b, "  \"files\": [\n") != 0) goto fail;
    for (size_t i = 0; i < n; i++) {
        char line[256];
        uint32_t sum = bundle_fnv1a(items[i].data, items[i].size);
        if (js_add(&b, "    {\"name\": ") != 0 || js_add_json_string(&b, items[i].name) != 0) goto fail;
        snprintf(line, sizeof(line), ", \"size\": %zu, \"fnv1a\": \"%08x\"}%s\n",
                 items[i].size, sum, i + 1 < n ? "," : "");
        if (js_add(&b, line) != 0) goto fail;
    }
    if (js_add(&b, "  ]\n}\n") != 0) goto fail;
    return b.data;
fail:
    free(b.data);
    return NULL;
}

static int cmd_bundle(int argc, char **argv) {
    const char *dir = NULL, *out = NULL, *manifest_file = NULL;
    const char *language = NULL, *license = NULL, *provenance = NULL, *source = NULL;
    int compress = 0, no_compile = 0;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--compress") == 0) compress = 1;
        else if (strcmp(argv[i], "--no-compile") == 0) no_compile = 1;
        else if (strcmp(argv[i], "--manifest") == 0 && i + 1 < argc) manifest_file = argv[++i];
        else if (strcmp(argv[i], "--language") == 0 && i + 1 < argc) language = argv[++i];
        else if (strcmp(argv[i], "--license") == 0 && i + 1 < argc) license = argv[++i];
        else if (strcmp(argv[i], "--provenance") == 0 && i + 1 < argc) provenance = argv[++i];
        else if (strcmp(argv[i], "--source") == 0 && i + 1 < argc) source = argv[++i];
        else if (!dir) dir = argv[i];
        else if (!out) out = argv[i];
        else {
            fprintf(stderr, "ll-data: unexpected argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (!dir || !out) {
        usage(stderr);
        return 1;
    }
    bundle_item *items = NULL;
    size_t n = 0, cap = 0;
    int rc = 1;
    if (walk_bundle_dir(dir, "", &items, &n, &cap, out) != 0) {
        fprintf(stderr, "ll-data: cannot read data directory %s\n", dir);
        goto done;
    }
    if (!no_compile) {
        int have_gp = bundle_find(items, n, "grammar.pack") != NULL;
        if (!have_gp) {
            char *p = join_path(dir, "grammar.xml");
            int has_xml = p && file_exists(p);
            free(p);
            if (has_xml) {
                unsigned char *data = NULL;
                size_t size = 0;
                if (make_pack_bytes(dir, 1, &data, &size) != 0) goto done;
                if (bundle_items_push(&items, &n, &cap, strdup("grammar.pack"), data, size) != 0) goto done;
                have_gp = 1;
            }
        }
        int have_dp = bundle_find(items, n, "disambiguation.pack") != NULL;
        if (!have_dp) {
            char *p = join_path(dir, "disambiguation.xml");
            int has_xml = p && file_exists(p);
            free(p);
            if (has_xml) {
                unsigned char *data = NULL;
                size_t size = 0;
                if (make_pack_bytes(dir, 0, &data, &size) != 0) goto done;
                if (bundle_items_push(&items, &n, &cap, strdup("disambiguation.pack"), data, size) != 0) goto done;
                have_dp = 1;
            }
        }
        if (have_gp) {
            bundle_remove(items, &n, "grammar.xml");
            bundle_remove(items, &n, "grammar-typography.xml");
            bundle_remove(items, &n, "grammar-extension.xml");
            bundle_remove(items, &n, "grammar-fixes.xml");
            bundle_remove(items, &n, "entities.ent");
        }
        if (have_dp) {
            bundle_remove(items, &n, "disambiguation.xml");
            bundle_remove(items, &n, "disambiguation-global.xml");
        }
        {
            char *p_style = join_path(dir, "style.xml");
            if (p_style && file_exists(p_style) && !bundle_find(items, n, "style.pack")) {
                unsigned char *pdata = NULL;
                size_t psize = 0;
                if (make_grammar_xml_pack_bytes(p_style, &pdata, &psize) != 0) {
                    free(p_style);
                    goto done;
                }
                if (bundle_items_push(&items, &n, &cap, strdup("style.pack"), pdata, psize) != 0) {
                    free(p_style);
                    goto done;
                }
            }
            free(p_style);
            if (bundle_find(items, n, "style.pack")) bundle_remove(items, &n, "style.xml");
        }
        /* Compile variant grammar/style XML files into packs inside the bundle. */
        {
            size_t snapshot_n = n;
            char **names_snap = (char **)calloc(snapshot_n ? snapshot_n : 1, sizeof(char *));
            if (names_snap) {
                for (size_t i = 0; i < snapshot_n; i++) names_snap[i] = strdup(items[i].name);
                for (size_t i = 0; i < snapshot_n; i++) {
                    const char *nm = names_snap[i];
                    if (!nm) continue;
                    const char *slash = strchr(nm, '/');
                    if (!slash || strchr(slash + 1, '/')) continue;
                    const char *base = slash + 1;
                    int is_grammar = strcmp(base, "grammar.xml") == 0;
                    int is_style = strcmp(base, "style.xml") == 0;
                    if (!is_grammar && !is_style) continue;
                    char *host_xml = join_path(dir, nm);
                    if (!host_xml) continue;
                    unsigned char *pdata = NULL;
                    size_t psize = 0;
                    if (make_grammar_xml_pack_bytes(host_xml, &pdata, &psize) == 0) {
                        size_t plen = (size_t)(slash - nm) + 1 + strlen(is_grammar ? "grammar.pack" : "style.pack") + 1;
                        char *pname = (char *)malloc(plen);
                        if (pname) {
                            snprintf(pname, plen, "%.*s/%s", (int)(slash - nm), nm,
                                     is_grammar ? "grammar.pack" : "style.pack");
                            if (bundle_find(items, n, pname)) {
                                free(pname);
                                free(pdata);
                            } else if (bundle_items_push(&items, &n, &cap, pname, pdata, psize) != 0) {
                                goto done;
                            }
                            bundle_remove(items, &n, nm);
                        } else {
                            free(pdata);
                        }
                    }
                    free(host_xml);
                }
                /* External entity files are only read by the XML loaders. */
                if (have_gp && have_dp)
                    for (size_t i = 0; i < snapshot_n; i++)
                        if (names_snap[i] && strncmp(names_snap[i], "entities/", 9) == 0)
                            bundle_remove(items, &n, names_snap[i]);
                for (size_t i = 0; i < snapshot_n; i++) free(names_snap[i]);
                free(names_snap);
            }
        }
    }
    unsigned char *manifest_data = NULL;
    size_t manifest_size = 0;
    if (manifest_file) {
        if (read_host_file(manifest_file, &manifest_data, &manifest_size) != 0) {
            fprintf(stderr, "ll-data: cannot read manifest %s\n", manifest_file);
            goto done;
        }
    } else {
        char *m = build_auto_manifest(items, n, language, license, provenance, source, compress);
        if (!m) { fprintf(stderr, "ll-data: out of memory\n"); goto done; }
        manifest_data = (unsigned char *)m;
        manifest_size = strlen(m);
    }
    if (bundle_items_push(&items, &n, &cap, strdup("manifest.json"), manifest_data, manifest_size) != 0) {
        manifest_data = NULL;
        goto done;
    }
    manifest_data = NULL;
    if (n > 1) qsort(items, n, sizeof(bundle_item), bundle_item_cmp);
    const char **names = (const char **)calloc(n ? n : 1, sizeof(char *));
    const unsigned char **datas = (const unsigned char **)calloc(n ? n : 1, sizeof(unsigned char *));
    size_t *sizes = (size_t *)calloc(n ? n : 1, sizeof(size_t));
    if (!names || !datas || !sizes) {
        free(names); free(datas); free(sizes);
        fprintf(stderr, "ll-data: out of memory\n");
        goto done;
    }
    for (size_t i = 0; i < n; i++) {
        names[i] = items[i].name;
        datas[i] = items[i].data;
        sizes[i] = items[i].size;
    }
    char err[512] = {0};
    if (ll_bundle_write(out, names, datas, sizes, n, compress, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s\n", err[0] ? err : "bundle write failed");
    } else {
        struct stat st;
        unsigned long long sz = stat(out, &st) == 0 ? (unsigned long long)st.st_size : 0;
        printf("%s: %zu entries, %llu bytes (%s)\n", out, n, sz, compress ? "zlib" : "stored");
        rc = 0;
    }
    free(names);
    free(datas);
    free(sizes);
done:
    free(manifest_data);
    bundle_items_free(items, n);
    return rc;
}

static int cmd_bundle_info(const char *path) {
    ll_bundle *b = NULL;
    char err[512] = {0};
    if (ll_bundle_open(path, &b, err, sizeof(err)) != 0) {
        fprintf(stderr, "ll-data: %s: %s\n", path, err[0] ? err : "invalid bundle");
        return 1;
    }
    size_t count = ll_bundle_entry_count(b);
    printf("file: %s\nentries: %zu\n", path, count);
    for (size_t i = 0; i < count; i++)
        printf("  %s (%u bytes)\n", ll_bundle_entry_name(b, i), ll_bundle_entry_size(b, i));
    char *manifest = NULL;
    size_t mlen = 0;
    if (ll_bundle_read(b, "manifest.json", &manifest, &mlen, err, sizeof(err)) == 0) {
        printf("manifest:\n%s", manifest);
        if (mlen == 0 || manifest[mlen - 1] != '\n') putchar('\n');
        free(manifest);
    }
    ll_bundle_free(b);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(stderr);
        return 1;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        usage(stdout);
        return 0;
    }
    if (strcmp(argv[1], "compile") == 0) return cmd_compile(argc - 2, argv + 2);
    if (strcmp(argv[1], "grammar") == 0) return cmd_grammar(argc - 2, argv + 2);
    if (strcmp(argv[1], "disambig") == 0) return cmd_disambig(argc - 2, argv + 2);
    if (strcmp(argv[1], "info") == 0) {
        if (argc != 3) {
            usage(stderr);
            return 1;
        }
        return cmd_info(argv[2]);
    }
    if (strcmp(argv[1], "bundle") == 0) return cmd_bundle(argc - 2, argv + 2);
    if (strcmp(argv[1], "bundle-info") == 0) {
        if (argc != 3) {
            usage(stderr);
            return 1;
        }
        return cmd_bundle_info(argv[2]);
    }
    fprintf(stderr, "ll-data: unknown command: %s\n", argv[1]);
    usage(stderr);
    return 1;
}
