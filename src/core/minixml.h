#ifndef LL_MINIXML_H
#define LL_MINIXML_H

#include <stddef.h>

/* Small self-contained XML DOM parser for the limited XML files used at
 * runtime when libxml2 is not available (segment.srx, tags.tagdict). It
 * supports elements, attributes, comments, processing instructions, CDATA,
 * and predefined/numeric character entities. */

typedef struct ll_mini_xml_node {
    char *name;
    char *text;
    char **attr_names;
    char **attr_vals;
    size_t n_attrs;
    struct ll_mini_xml_node **children;
    size_t n_children;
} ll_mini_xml_node;

ll_mini_xml_node *ll_mini_xml_parse(const char *data, size_t len, char *err, size_t errsz);
void ll_mini_xml_free(ll_mini_xml_node *node);
const char *ll_mini_xml_attr(const ll_mini_xml_node *node, const char *name);
const ll_mini_xml_node *ll_mini_xml_child(const ll_mini_xml_node *node, const char *name);
const char *ll_mini_xml_text(const ll_mini_xml_node *node);

#endif
