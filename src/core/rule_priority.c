#include "core/internal.h"

#include <string.h>

/* Language.getPriorityForId default implementation (LanguageTool 6.8). */
int ll_base_priority_for_id(const char *id) {
    if (!id) return 0;
    /* equalsIgnoreCase("TOO_LONG_SENTENCE") */
    const char *tls = "TOO_LONG_SENTENCE";
    size_t i = 0;
    for (; id[i] && tls[i]; i++) {
        char a = id[i], b = tls[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) break;
    }
    if (!id[i] && !tls[i]) return -101;
    if (strcmp(id, "REPETITIONS_STYLE") == 0) return -55;
    if (strstr(id, "STYLE") != NULL) return -50;
    return 0;
}

int ll_language_priority_for_id(const ll_language *lang, const char *id) {
    if (!id) return 0;
    if (lang && lang->ops && lang->ops->rule_priority_for_id)
        return lang->ops->rule_priority_for_id((ll_language *)lang, id);
    return ll_base_priority_for_id(id);
}

/* Language.getRulePriority(Rule). */
int ll_rule_priority(const ll_language *lang, const ll_rule *rule) {
    if (!rule) return 0;
    int cat_prio = ll_language_priority_for_id(lang, rule->category_id);
    int rule_prio = ll_language_priority_for_id(lang, rule->id);
    if (rule_prio != 0) return rule_prio;
    if (rule->priority != 0) return rule->priority;
    if (cat_prio != 0) return cat_prio;
    if (lang && lang->ops && lang->ops->default_style_priority != 0 && rule->type &&
        strcmp(rule->type, "style") == 0)
        return lang->ops->default_style_priority;
    return 0;
}
