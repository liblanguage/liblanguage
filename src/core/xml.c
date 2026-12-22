#include "core/xml.h"
#include "core/util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *name;
    char *value;
} entity_entry;

typedef struct {
    entity_entry *items;
    size_t n, cap;
} entity_map;

static void entity_map_free(entity_map *m) {
    for (size_t i = 0; i < m->n; i++) {
        free(m->items[i].name);
        free(m->items[i].value);
    }
    free(m->items);
}

static void entity_map_add(entity_map *m, const char *name, size_t nlen, char *value) {
    if (m->n == m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 16;
        entity_entry *ni = (entity_entry *)realloc(m->items, nc * sizeof(entity_entry));
        if (!ni) {
            free(value);
            return;
        }
        m->items = ni;
        m->cap = nc;
    }
    m->items[m->n].name = strndup(name, nlen);
    m->items[m->n].value = value;
    m->n++;
}

static const char *entity_find(const entity_map *m, const char *name, size_t nlen) {
    for (size_t i = 0; i < m->n; i++) {
        if (strlen(m->items[i].name) == nlen && memcmp(m->items[i].name, name, nlen) == 0)
            return m->items[i].value;
    }
    return NULL;
}

/* Decode numeric char refs and basic XML entities inside an entity value. */
static char *decode_entity_value(const char *s, size_t len) {
    size_t cap = len * 4 + 8;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (o + 8 >= cap) {
            cap *= 2;
            char *tmp = (char *)realloc(out, cap);
            if (!tmp) {
                free(out);
                return NULL;
            }
            out = tmp;
        }
        if (s[i] == '&') {
            size_t semi = i + 1;
            while (semi < len && s[semi] != ';' && semi - i < 16) semi++;
            if (semi < len && s[semi] == ';') {
                char ref[24];
                size_t rl = semi - i - 1;
                if (rl < sizeof(ref)) {
                    memcpy(ref, s + i + 1, rl);
                    ref[rl] = '\0';
                    if (ref[0] == '#') {
                        unsigned long cp = 0;
                        if (ref[1] == 'x' || ref[1] == 'X')
                            cp = strtoul(ref + 2, NULL, 16);
                        else
                            cp = strtoul(ref + 1, NULL, 10);
                        if (cp > 0 && cp <= 0x10FFFF) {
                            /* encode UTF-8 */
                            if (cp < 0x80) {
                                out[o++] = (char)cp;
                            } else if (cp < 0x800) {
                                out[o++] = (char)(0xC0 | (cp >> 6));
                                out[o++] = (char)(0x80 | (cp & 0x3F));
                            } else if (cp < 0x10000) {
                                out[o++] = (char)(0xE0 | (cp >> 12));
                                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                                out[o++] = (char)(0x80 | (cp & 0x3F));
                            } else {
                                out[o++] = (char)(0xF0 | (cp >> 18));
                                out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                                out[o++] = (char)(0x80 | (cp & 0x3F));
                            }
                            i = semi + 1;
                            continue;
                        }
                    } else if (strcmp(ref, "lt") == 0) {
                        out[o++] = '<';
                        i = semi + 1;
                        continue;
                    } else if (strcmp(ref, "gt") == 0) {
                        out[o++] = '>';
                        i = semi + 1;
                        continue;
                    } else if (strcmp(ref, "quot") == 0) {
                        out[o++] = '"';
                        i = semi + 1;
                        continue;
                    } else if (strcmp(ref, "apos") == 0) {
                        out[o++] = '\'';
                        i = semi + 1;
                        continue;
                    } else if (strcmp(ref, "amp") == 0) {
                        out[o++] = '&';
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out[o++] = s[i++];
    }
    out[o] = '\0';
    return out;
}

/* External entity files are referenced with the path they have in the
 * LanguageTool source tree. Data directories keep the last directory level
 * ("entities/chars.ent"), next to the XML file or one level above it (variant
 * rule files). */
static int read_external_entity(const char *xml_path, const char *system_id, size_t sys_len,
                                char **out, char *err, size_t errsz) {
    const char *rel = system_id + sys_len;
    int slashes = 0;
    while (rel > system_id) {
        if (rel[-1] == '/' && ++slashes == 2) break;
        rel--;
    }
    size_t rel_len = (size_t)(system_id + sys_len - rel);
    const char *slash = strrchr(xml_path, '/');
    size_t dir_len = slash ? (size_t)(slash - xml_path) + 1 : 0;
    char *path = (char *)malloc(dir_len + rel_len + 1);
    if (!path) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    for (int level = 0; level < 2; level++) {
        memcpy(path, xml_path, dir_len);
        memcpy(path + dir_len, rel, rel_len);
        path[dir_len + rel_len] = '\0';
        char dummy[64];
        if (ll_read_file(path, out, NULL, dummy, sizeof(dummy)) == 0) {
            free(path);
            return 0;
        }
        /* Parent directory; an empty prefix means there is none to try. */
        if (dir_len < 2) break;
        dir_len--;
        while (dir_len > 0 && xml_path[dir_len - 1] != '/') dir_len--;
        if (dir_len == 0) break;
    }
    free(path);
    ll_set_error(err, errsz, "cannot open external entity %.*s of %s", (int)rel_len, rel, xml_path);
    return -1;
}

/* Collects general entities. Parameter entities declared with SYSTEM are
 * loaded where they are referenced ("%name;"), as an XML parser does; the
 * first declaration of an entity wins. */
static int parse_entities_text(const char *text, const char *xml_path, entity_map *m,
                               entity_map *params, char *err, size_t errsz) {
    const char *p = text;
    while (*p) {
        /* Ignore declarations inside XML comments (LanguageTool data often
         * leaves an older definition commented out before the active one). */
        if (p[0] == '<' && p[1] == '!' && p[2] == '-' && p[3] == '-') {
            const char *e = strstr(p + 4, "-->");
            if (!e) break;
            p = e + 3;
            continue;
        }
        if (params && strncmp(p, "<rules", 6) == 0) params = NULL; /* end of the DTD */
        if (params && *p == '%') {
            const char *name = p + 1;
            const char *e = name;
            while (isalnum((unsigned char)*e) || *e == '_' || *e == '-' || *e == '.') e++;
            const char *system_id = *e == ';' ? entity_find(params, name, (size_t)(e - name)) : NULL;
            if (system_id) {
                char *ext = NULL;
                if (read_external_entity(xml_path, system_id, strlen(system_id), &ext, err, errsz) != 0)
                    return -1;
                int rc = parse_entities_text(ext, xml_path, m, NULL, err, errsz);
                free(ext);
                if (rc != 0) return -1;
                p = e + 1;
                continue;
            }
        }
        if (strncmp(p, "<!ENTITY", 8) != 0) {
            p++;
            continue;
        }
        p += 8;
        while (*p && isspace((unsigned char)*p)) p++;
        int is_param = *p == '%';
        if (is_param) {
            p++;
            while (*p && isspace((unsigned char)*p)) p++;
        }
        const char *name = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        size_t nlen = (size_t)(p - name);
        while (*p && isspace((unsigned char)*p)) p++;
        int is_system = strncmp(p, "SYSTEM", 6) == 0;
        while (*p && *p != '"' && *p != '\'') p++;
        if (*p != '"' && *p != '\'') break;
        char quote = *p++;
        const char *val = p;
        while (*p && *p != quote) p++;
        if (*p != quote) break;
        size_t vlen = (size_t)(p - val);
        p++;
        if (is_param) {
            if (params && is_system && !entity_find(params, name, nlen)) {
                char *copy = strndup(val, vlen);
                if (copy) entity_map_add(params, name, nlen, copy);
            }
            continue;
        }
        if (!entity_find(m, name, nlen)) {
            char *decoded = decode_entity_value(val, vlen);
            if (decoded) entity_map_add(m, name, nlen, decoded);
        }
    }
    return 0;
}

static int load_entities(const char *path, entity_map *m, char *err, size_t errsz) {
    memset(m, 0, sizeof(*m));
    if (!path || !*path) return 0;
    char *text = NULL;
    if (ll_read_file(path, &text, NULL, err, errsz) != 0) return -1;
    int rc = parse_entities_text(text, path, m, NULL, err, errsz);
    free(text);
    return rc;
}

static char *expand_entities_text(const char *doc, const entity_map *ents) {
    const char *start = strstr(doc, "<rules");
    if (start) doc = start;
    char *cur = strdup(doc);
    if (!cur) return NULL;
    for (int pass = 0; pass < 4; pass++) {
        size_t len = strlen(cur);
        size_t cap = len + 1024;
        char *out = (char *)malloc(cap);
        if (!out) {
            free(cur);
            return NULL;
        }
        size_t o = 0;
        int changed = 0;
        for (size_t i = 0; i < len;) {
            if (cur[i] == '&') {
                size_t j = i + 1;
                while (j < len && (isalnum((unsigned char)cur[j]) || cur[j] == '_' || cur[j] == '.')) j++;
                if (j < len && cur[j] == ';' && j > i + 1) {
                    const char *val = entity_find(ents, cur + i + 1, j - i - 1);
                    if (val) {
                        size_t vl = strlen(val);
                        if (o + vl + 8 >= cap) {
                            cap = (o + vl + 8) * 2;
                            char *tmp = (char *)realloc(out, cap);
                            if (!tmp) {
                                free(out);
                                free(cur);
                                return NULL;
                            }
                            out = tmp;
                        }
                        memcpy(out + o, val, vl);
                        o += vl;
                        i = j + 1;
                        changed = 1;
                        continue;
                    }
                }
            }
            if (o + 4 >= cap) {
                cap *= 2;
                char *tmp = (char *)realloc(out, cap);
                if (!tmp) {
                    free(out);
                    free(cur);
                    return NULL;
                }
                out = tmp;
            }
            out[o++] = cur[i++];
        }
        out[o] = '\0';
        free(cur);
        cur = out;
        if (!changed) break;
    }
    return cur;
}

xmlDocPtr ll_xml_load_rules(const char *xml_path, const char *entities_path,
                            char *err, size_t errsz) {
    entity_map ents;
    if (load_entities(entities_path, &ents, err, errsz) != 0) return NULL;
    char *doc_text = NULL;
    if (ll_read_file(xml_path, &doc_text, NULL, err, errsz) != 0) {
        entity_map_free(&ents);
        return NULL;
    }
    entity_map params;
    memset(&params, 0, sizeof(params));
    int prc = parse_entities_text(doc_text, xml_path, &ents, &params, err, errsz);
    entity_map_free(&params);
    if (prc != 0) {
        free(doc_text);
        entity_map_free(&ents);
        return NULL;
    }
    char *expanded = expand_entities_text(doc_text, &ents);
    free(doc_text);
    entity_map_free(&ents);
    if (!expanded) {
        ll_set_error(err, errsz, "out of memory expanding entities");
        return NULL;
    }
    xmlDocPtr doc = xmlReadMemory(expanded, (int)strlen(expanded), xml_path, NULL,
                                  XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    free(expanded);
    if (!doc) {
        ll_set_error(err, errsz, "cannot parse XML %s", xml_path);
        return NULL;
    }
    return doc;
}

int ll_xml_has_attr(xmlNodePtr node, const char *name) {
    return xmlHasProp(node, BAD_CAST name) != NULL;
}

char *ll_xml_attr(xmlNodePtr node, const char *name) {
    xmlChar *v = xmlGetProp(node, BAD_CAST name);
    if (!v) return NULL;
    char *r = strdup((const char *)v);
    xmlFree(v);
    return r;
}

int ll_xml_attr_is(xmlNodePtr node, const char *name, const char *value) {
    xmlChar *v = xmlGetProp(node, BAD_CAST name);
    if (!v) return 0;
    int eq = strcmp((const char *)v, value) == 0;
    xmlFree(v);
    return eq;
}

int ll_xml_attr_int(xmlNodePtr node, const char *name, int def) {
    xmlChar *v = xmlGetProp(node, BAD_CAST name);
    if (!v) return def;
    int r = atoi((const char *)v);
    xmlFree(v);
    return r;
}

char *ll_xml_direct_text(xmlNodePtr node) {
    size_t cap = 64, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    out[0] = '\0';
    for (xmlNodePtr c = node ? node->children : NULL; c; c = c->next) {
        if (c->type != XML_TEXT_NODE && c->type != XML_CDATA_SECTION_NODE) continue;
        const char *t = (const char *)c->content;
        if (!t) continue;
        size_t tl = strlen(t);
        if (len + tl + 1 > cap) {
            cap = (len + tl + 1) * 2;
            char *tmp = (char *)realloc(out, cap);
            if (!tmp) {
                free(out);
                return NULL;
            }
            out = tmp;
        }
        memcpy(out + len, t, tl);
        len += tl;
        out[len] = '\0';
    }
    return out;
}

char *ll_xml_inner_text(xmlNodePtr node) {
    if (!node) return strdup("");
    xmlChar *content = xmlNodeGetContent(node);
    if (!content) return strdup("");
    char *r = strdup((const char *)content);
    xmlFree(content);
    return r;
}

xmlNodePtr ll_xml_child(xmlNodePtr parent, const char *name) {
    if (!parent) return NULL;
    for (xmlNodePtr c = parent->children; c; c = c->next) {
        if (c->type == XML_ELEMENT_NODE && strcmp((const char *)c->name, name) == 0) return c;
    }
    return NULL;
}

int ll_xml_is(xmlNodePtr node, const char *name) {
    return node && node->type == XML_ELEMENT_NODE && strcmp((const char *)node->name, name) == 0;
}

xmlNodePtr ll_xml_next_element(xmlNodePtr node) {
    if (!node) return NULL;
    for (xmlNodePtr c = node->next; c; c = c->next) {
        if (c->type == XML_ELEMENT_NODE) return c;
    }
    return NULL;
}
