#ifndef LL_XML_H
#define LL_XML_H

#include <libxml/parser.h>
#include <libxml/tree.h>
#include <stddef.h>

/* Expands entities.ent into the XML file and parses it with libxml2.
 * Returns a parsed document whose root is <rules>, or NULL on error. */
xmlDocPtr ll_xml_load_rules(const char *xml_path, const char *entities_path,
                            char *err, size_t errsz);

/* Attribute helpers (returned strings are malloc'd, caller frees). */
int ll_xml_has_attr(xmlNodePtr node, const char *name);
char *ll_xml_attr(xmlNodePtr node, const char *name);
int ll_xml_attr_is(xmlNodePtr node, const char *name, const char *value);
int ll_xml_attr_int(xmlNodePtr node, const char *name, int def);
/* Direct text children concatenated (not descendants). */
char *ll_xml_direct_text(xmlNodePtr node);
/* Recursive text content (xmlNodeGetContent) as malloc'd string. */
char *ll_xml_inner_text(xmlNodePtr node);
/* First child element with the given name, or NULL. */
xmlNodePtr ll_xml_child(xmlNodePtr parent, const char *name);
int ll_xml_is(xmlNodePtr node, const char *name);
xmlNodePtr ll_xml_next_element(xmlNodePtr node);

#endif
