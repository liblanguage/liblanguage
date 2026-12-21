#include "core/minixml.h"
#include "core/util.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *s;
    size_t len, pos;
    char *err;
    size_t errsz;
    int failed;
} mparser;

static void mp_fail(mparser *p, const char *msg) {
    if (!p->failed) {
        p->failed = 1;
        ll_set_error(p->err, p->errsz, "XML parse error at byte %zu: %s", p->pos, msg);
    }
}

static void mp_skip_ws(mparser *p) {
    while (p->pos < p->len && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static int mp_starts(const mparser *p, const char *lit) {
    size_t n = strlen(lit);
    return p->pos + n <= p->len && memcmp(p->s + p->pos, lit, n) == 0;
}

static void mp_skip_until(mparser *p, const char *end) {
    size_t n = strlen(end);
    while (p->pos < p->len) {
        if (p->pos + n <= p->len && memcmp(p->s + p->pos, end, n) == 0) {
            p->pos += n;
            return;
        }
        p->pos++;
    }
    mp_fail(p, "unterminated construct");
}

static char *mp_dup_range(const char *s, size_t n) {
    char *r = (char *)malloc(n + 1);
    if (!r) return NULL;
    memcpy(r, s, n);
    r[n] = '\0';
    return r;
}

typedef struct {
    char *data;
    size_t len, cap;
} mbuf;

static int mb_append(mbuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        while (nc < b->len + n + 1) nc *= 2;
        char *nd = (char *)realloc(b->data, nc);
        if (!nd) return -1;
        b->data = nd;
        b->cap = nc;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int mb_append_utf8(mbuf *b, uint32_t cp) {
    char tmp[4];
    size_t n = 0;
    if (cp < 0x80) tmp[n++] = (char)cp;
    else if (cp < 0x800) {
        tmp[n++] = (char)(0xC0 | (cp >> 6));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        tmp[n++] = (char)(0xE0 | (cp >> 12));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (char)(0xF0 | (cp >> 18));
        tmp[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    }
    return mb_append(b, tmp, n);
}

static int mp_decode_append(mparser *p, mbuf *b, const char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        if (s[i] != '&') {
            if (mb_append(b, s + i, 1) != 0) { mp_fail(p, "out of memory"); return -1; }
            i++;
            continue;
        }
        size_t semi = i + 1;
        while (semi < n && semi - i < 16 && s[semi] != ';') semi++;
        if (semi >= n || s[semi] != ';') {
            if (mb_append(b, "&", 1) != 0) { mp_fail(p, "out of memory"); return -1; }
            i++;
            continue;
        }
        const char *ent = s + i + 1;
        size_t el = semi - i - 1;
        int handled = 1;
        if (el == 3 && memcmp(ent, "amp", 3) == 0) {
            if (mb_append(b, "&", 1) != 0) handled = -1;
        } else if (el == 2 && memcmp(ent, "lt", 2) == 0) {
            if (mb_append(b, "<", 1) != 0) handled = -1;
        } else if (el == 2 && memcmp(ent, "gt", 2) == 0) {
            if (mb_append(b, ">", 1) != 0) handled = -1;
        } else if (el == 4 && memcmp(ent, "quot", 4) == 0) {
            if (mb_append(b, "\"", 1) != 0) handled = -1;
        } else if (el == 4 && memcmp(ent, "apos", 4) == 0) {
            if (mb_append(b, "'", 1) != 0) handled = -1;
        } else if (el >= 2 && ent[0] == '#') {
            uint32_t cp = 0;
            size_t k = 1;
            int hex = (ent[1] == 'x' || ent[1] == 'X');
            if (hex) k = 2;
            if (k >= el) handled = 0;
            else {
                for (; k < el; k++) {
                    int d;
                    char c = ent[k];
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (hex && c >= 'a' && c <= 'f') d = c - 'a' + 10;
                    else if (hex && c >= 'A' && c <= 'F') d = c - 'A' + 10;
                    else { handled = 0; break; }
                    cp = cp * (hex ? 16 : 10) + (uint32_t)d;
                    if (cp > 0x10FFFF) { handled = 0; break; }
                }
                if (handled && mb_append_utf8(b, cp) != 0) handled = -1;
            }
        } else {
            handled = 0;
        }
        if (handled < 0) { mp_fail(p, "out of memory"); return -1; }
        if (!handled) {
            if (mb_append(b, s + i, semi - i + 1) != 0) { mp_fail(p, "out of memory"); return -1; }
        }
        i = semi + 1;
    }
    return 0;
}

static char *mp_parse_name(mparser *p) {
    size_t start = p->pos;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos];
        if (isspace(c) || c == '>' || c == '/' || c == '=') break;
        p->pos++;
    }
    if (p->pos == start) {
        mp_fail(p, "expected name");
        return NULL;
    }
    return mp_dup_range(p->s + start, p->pos - start);
}

static int node_add_attr(ll_mini_xml_node *node, char *name, char *val) {
    char **nn = (char **)realloc(node->attr_names, (node->n_attrs + 1) * sizeof(char *));
    if (!nn) { free(name); free(val); return -1; }
    node->attr_names = nn;
    char **nv = (char **)realloc(node->attr_vals, (node->n_attrs + 1) * sizeof(char *));
    if (!nv) { free(name); free(val); return -1; }
    node->attr_vals = nv;
    node->attr_names[node->n_attrs] = name;
    node->attr_vals[node->n_attrs] = val;
    node->n_attrs++;
    return 0;
}

static int node_add_child(ll_mini_xml_node *parent, ll_mini_xml_node *child) {
    ll_mini_xml_node **nc = (ll_mini_xml_node **)realloc(
        parent->children, (parent->n_children + 1) * sizeof(ll_mini_xml_node *));
    if (!nc) return -1;
    parent->children = nc;
    parent->children[parent->n_children++] = child;
    return 0;
}

static void node_set_text(ll_mini_xml_node *node, mbuf *b) {
    if (!node->text && b->data) {
        node->text = b->data;
        b->data = NULL;
        b->len = b->cap = 0;
    } else if (b->data) {
        free(node->text);
        node->text = b->data;
        b->data = NULL;
        b->len = b->cap = 0;
    }
}

static ll_mini_xml_node *parse_element(mparser *p, int depth) {
    if (depth > 512) {
        mp_fail(p, "nesting too deep");
        return NULL;
    }
    if (p->pos >= p->len || p->s[p->pos] != '<') {
        mp_fail(p, "expected '<'");
        return NULL;
    }
    p->pos++;
    ll_mini_xml_node *node = (ll_mini_xml_node *)calloc(1, sizeof(*node));
    if (!node) { mp_fail(p, "out of memory"); return NULL; }
    node->name = mp_parse_name(p);
    if (!node->name) { ll_mini_xml_free(node); return NULL; }
    for (;;) {
        mp_skip_ws(p);
        if (p->pos >= p->len) { mp_fail(p, "unterminated start tag"); ll_mini_xml_free(node); return NULL; }
        char c = p->s[p->pos];
        if (c == '>') {
            p->pos++;
            break;
        }
        if (c == '/' && p->pos + 1 < p->len && p->s[p->pos + 1] == '>') {
            p->pos += 2;
            return node;
        }
        char *aname = mp_parse_name(p);
        if (!aname) { ll_mini_xml_free(node); return NULL; }
        mp_skip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != '=') {
            free(aname);
            mp_fail(p, "expected '=' after attribute name");
            ll_mini_xml_free(node);
            return NULL;
        }
        p->pos++;
        mp_skip_ws(p);
        if (p->pos >= p->len || (p->s[p->pos] != '"' && p->s[p->pos] != '\'')) {
            free(aname);
            mp_fail(p, "expected quoted attribute value");
            ll_mini_xml_free(node);
            return NULL;
        }
        char q = p->s[p->pos++];
        size_t vstart = p->pos;
        while (p->pos < p->len && p->s[p->pos] != q) p->pos++;
        if (p->pos >= p->len) {
            free(aname);
            mp_fail(p, "unterminated attribute value");
            ll_mini_xml_free(node);
            return NULL;
        }
        size_t vlen = p->pos - vstart;
        p->pos++;
        mbuf vb = {0};
        if (mp_decode_append(p, &vb, p->s + vstart, vlen) != 0) {
            free(aname);
            free(vb.data);
            ll_mini_xml_free(node);
            return NULL;
        }
        char *val = vb.data ? vb.data : strdup("");
        if (!val || node_add_attr(node, aname, val) != 0) {
            free(val);
            mp_fail(p, "out of memory");
            ll_mini_xml_free(node);
            return NULL;
        }
    }
    mbuf text = {0};
    while (p->pos < p->len) {
        if (p->s[p->pos] == '<') {
            if (mp_starts(p, "</")) {
                p->pos += 2;
                char *cname = mp_parse_name(p);
                if (!cname) { free(text.data); ll_mini_xml_free(node); return NULL; }
                mp_skip_ws(p);
                if (p->pos >= p->len || p->s[p->pos] != '>') {
                    free(cname);
                    mp_fail(p, "expected '>' in closing tag");
                    free(text.data);
                    ll_mini_xml_free(node);
                    return NULL;
                }
                p->pos++;
                if (strcmp(cname, node->name) != 0) {
                    free(cname);
                    mp_fail(p, "mismatched closing tag");
                    free(text.data);
                    ll_mini_xml_free(node);
                    return NULL;
                }
                free(cname);
                node_set_text(node, &text);
                free(text.data);
                return node;
            }
            if (mp_starts(p, "<!--")) {
                p->pos += 4;
                mp_skip_until(p, "-->");
                if (p->failed) break;
                continue;
            }
            if (mp_starts(p, "<?")) {
                p->pos += 2;
                mp_skip_until(p, "?>");
                if (p->failed) break;
                continue;
            }
            if (mp_starts(p, "<![CDATA[")) {
                p->pos += 9;
                size_t start = p->pos;
                while (p->pos + 2 < p->len &&
                       !(p->s[p->pos] == ']' && p->s[p->pos + 1] == ']' && p->s[p->pos + 2] == '>'))
                    p->pos++;
                if (p->pos + 2 >= p->len) { mp_fail(p, "unterminated CDATA"); break; }
                if (mb_append(&text, p->s + start, p->pos - start) != 0) {
                    mp_fail(p, "out of memory");
                    break;
                }
                p->pos += 3;
                continue;
            }
            if (mp_starts(p, "<!")) {
                p->pos += 2;
                mp_skip_until(p, ">");
                if (p->failed) break;
                continue;
            }
            ll_mini_xml_node *child = parse_element(p, depth + 1);
            if (!child) break;
            if (node_add_child(node, child) != 0) {
                ll_mini_xml_free(child);
                mp_fail(p, "out of memory");
                break;
            }
            continue;
        }
        size_t start = p->pos;
        while (p->pos < p->len && p->s[p->pos] != '<') p->pos++;
        if (mp_decode_append(p, &text, p->s + start, p->pos - start) != 0) break;
    }
    if (!p->failed) mp_fail(p, "unclosed element");
    free(text.data);
    ll_mini_xml_free(node);
    return NULL;
}

ll_mini_xml_node *ll_mini_xml_parse(const char *data, size_t len, char *err, size_t errsz) {
    if (!data) {
        ll_set_error(err, errsz, "XML parse error: NULL input");
        return NULL;
    }
    mparser p = {data, len, 0, err, errsz, 0};
    for (;;) {
        mp_skip_ws(&p);
        if (p.pos >= p.len) {
            mp_fail(&p, "no root element");
            return NULL;
        }
        if (p.s[p.pos] != '<') {
            mp_fail(&p, "text before root element");
            return NULL;
        }
        if (mp_starts(&p, "<?")) {
            p.pos += 2;
            mp_skip_until(&p, "?>");
            if (p.failed) return NULL;
            continue;
        }
        if (mp_starts(&p, "<!--")) {
            p.pos += 4;
            mp_skip_until(&p, "-->");
            if (p.failed) return NULL;
            continue;
        }
        if (mp_starts(&p, "<!")) {
            p.pos += 2;
            mp_skip_until(&p, ">");
            if (p.failed) return NULL;
            continue;
        }
        break;
    }
    ll_mini_xml_node *root = parse_element(&p, 0);
    if (!root) return NULL;
    for (;;) {
        mp_skip_ws(&p);
        if (p.pos >= p.len) break;
        if (mp_starts(&p, "<!--")) {
            p.pos += 4;
            mp_skip_until(&p, "-->");
            if (p.failed) { ll_mini_xml_free(root); return NULL; }
            continue;
        }
        if (mp_starts(&p, "<?")) {
            p.pos += 2;
            mp_skip_until(&p, "?>");
            if (p.failed) { ll_mini_xml_free(root); return NULL; }
            continue;
        }
        mp_fail(&p, "trailing content after root element");
        ll_mini_xml_free(root);
        return NULL;
    }
    return root;
}

void ll_mini_xml_free(ll_mini_xml_node *node) {
    if (!node) return;
    free(node->name);
    free(node->text);
    for (size_t i = 0; i < node->n_attrs; i++) {
        free(node->attr_names[i]);
        free(node->attr_vals[i]);
    }
    free(node->attr_names);
    free(node->attr_vals);
    for (size_t i = 0; i < node->n_children; i++) ll_mini_xml_free(node->children[i]);
    free(node->children);
    free(node);
}

const char *ll_mini_xml_attr(const ll_mini_xml_node *node, const char *name) {
    if (!node || !name) return NULL;
    for (size_t i = 0; i < node->n_attrs; i++)
        if (strcmp(node->attr_names[i], name) == 0) return node->attr_vals[i];
    return NULL;
}

const ll_mini_xml_node *ll_mini_xml_child(const ll_mini_xml_node *node, const char *name) {
    if (!node || !name) return NULL;
    for (size_t i = 0; i < node->n_children; i++)
        if (strcmp(node->children[i]->name, name) == 0) return node->children[i];
    return NULL;
}

const char *ll_mini_xml_text(const ll_mini_xml_node *node) {
    return node && node->text ? node->text : "";
}
