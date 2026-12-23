#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SUJETO_VERBO_CONCORDANCIA: number agreement between a subject and a verb that are not next
 * to each other, or a subject that is not at the start of the sentence. It is not a
 * LanguageTool rule. The simple cases are in SUJETO_VERBO_NUMERO (grammar-extension.xml).
 *
 * It looks for the places where a subject can start, reads the subject with its complements,
 * and compares its number with the verb that follows. It gives up on anything it does not
 * understand: a missed error is better than a false one. */

enum { NUM_NONE = 0, NUM_SG, NUM_PL };

static int word_in(const char *w, const char *const *list) {
    for (; *list; list++)
        if (strcmp(w, *list) == 0) return 1;
    return 0;
}

static int is_word(const ll_token *t, const char *const *list) {
    char *low = ll_utf8_tolower(t->text);
    int r = low && word_in(low, list);
    free(low);
    return r;
}

static int has_lemma(const ll_token *t, const char *const *list) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].lemma && word_in(t->readings[i].lemma, list)) return 1;
    return 0;
}

/* The tag of a word, without the marks of the disambiguator and the sentence. */
static const char *real_pos(const ll_reading *r) {
    const char *p = r->pos;
    if (!p || *p < 'A' || *p > 'Z' || strncmp(p, "SENT_", 5) == 0 || strncmp(p, "PARA_", 5) == 0)
        return NULL;
    return p;
}

static int has_pos(const ll_token *t, const char *prefix) {
    size_t n = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (p && strncmp(p, prefix, n) == 0) return 1;
    }
    return 0;
}

static int is_capitalized(const ll_token *t) {
    char *low = ll_utf8_tolower(t->text);
    int r = !low || strcmp(low, t->text) != 0;
    free(low);
    return r;
}

static const char *const DET_SG[] = {"el", "la", "un", "una", "este", "esta", "ese", "esa",
    "aquel", "aquella", "mi", "tu", "su", "nuestro", "nuestra", "vuestro", "vuestra", "algún",
    "alguna", "ningún", "ninguna", "todo", "toda", "cada", "cierto", "cierta", "otro", "otra",
    "cualquier", "cuanto", "cuanta", "tanto", "tanta", "poco", "poca", "mucho", "mucha", "demasiado",
    "demasiada", NULL};
static const char *const DET_PL[] = {"los", "las", "unos", "unas", "estos", "estas", "esos", "esas",
    "aquellos", "aquellas", "mis", "tus", "sus", "nuestros", "nuestras", "vuestros", "vuestras",
    "algunos", "algunas", "ningunos", "ningunas", "todos", "todas", "ambos", "ambas", "varios",
    "varias", "otros", "otras", "cuantos", "cuantas", "tantos", "tantas", "pocos", "pocas",
    "muchos", "muchas", "demasiados", "demasiadas", "diversos", "diversas", "distintos",
    "distintas", "sendos", "sendas", NULL};
/* Determiners already covered by SUJETO_VERBO_NUMERO at the start of a sentence. */
static const char *const XML_DET[] = {"el", "la", "este", "esta", "ese", "esa", "aquel", "aquella",
    "mi", "tu", "su", "nuestro", "nuestra", "vuestro", "vuestra", "los", "las", "estos", "estas",
    "esos", "esas", "aquellos", "aquellas", "mis", "tus", "sus", "nuestros", "nuestras",
    "vuestros", "vuestras", NULL};
/* "El año que viene abren", "La mayoría de los que vinieron saben" */
static const char *const NOT_SUBJECT[] = {"segundo", "minuto", "hora", "día", "noche", "mañana",
    "tarde", "madrugada", "semana", "mes", "año", "década", "siglo", "lunes", "martes",
    "miércoles", "jueves", "viernes", "sábado", "domingo", "vez", "momento", "época", "verano",
    "invierno", "otoño", "primavera", "temporada", "instante", "rato", "fin", "forma", "manera",
    "modo", "medida", "hecho", "verdad", "caso", NULL};
static const char *const COLLECTIVE[] = {"mayoría", "minoría", "mitad", "parte", "resto", "grupo",
    "par", "serie", "conjunto", "número", "cantidad", "totalidad", "multitud", "infinidad",
    "docena", "decena", "centenar", "millar", "tercio", "cuarto", "porcentaje", "puñado",
    "montón", "sinfín", "equipo", "pareja", "familia", "gente", "matrimonio", "tipo", "clase",
    "especie", "total", "masa", "muchedumbre", "variedad", "media", "sinnúmero", "millón",
    "generación", "porción", "fracción", "sección", NULL};
static const char *const CLITIC[] = {"me", "te", "se", "nos", "os", NULL};
static const char *const OBJECT_CLITIC[] = {"lo", "la", "los", "las", "le", "les", NULL};
static const char *const ADVERB[] = {"siempre", "nunca", "jamás", "también", "tampoco", "ya",
    "aún", "todavía", "solo", "sólo", "solamente", "únicamente", "casi", "quizá", "quizás",
    "además", "encima", "realmente", "actualmente", "normalmente", "generalmente", "simplemente",
    "precisamente", "exactamente", NULL};
static const char *const OPENING[] = {"¿", "¡", "\"", "«", "“", "—", "–", "-", NULL};
static const char *const CONNECTOR[] = {"pero", "y", "porque", "aunque", "si", "cuando", "como", NULL};
static const char *const SUBORDINATOR[] = {"porque", "aunque", "cuando", "mientras", "si", "donde", NULL};
/* "tal que la función...", "ya que los vecinos..." */
static const char *const BEFORE_QUE[] = {"tal", "ya", "así", "puesto", "dado", "siempre", "para",
    "hasta", "desde", "sin", NULL};
static const char *const WHOSE_SG[] = {"cuyo", "cuya", NULL};
static const char *const OF[] = {"de", "del", NULL};
static const char *const OTHER_PREP[] = {"con", "a", "entre", NULL};
/* One-letter words, which are not taken for the name of something ("la recta r"); "q" and "k"
 * stand for "que" in informal texts */
static const char *const NOT_SYMBOL[] = {"a", "e", "o", "u", "y", "q", "k", NULL};
static const char *const EACH[] = {"cada", "todo", "toda", "ningún", "ninguna", NULL};
static const char *const WHOSE_PL[] = {"cuyos", "cuyas", NULL};
static const char *const FRONTED[] = {"ayer", "hoy", "ahora", "entonces", "después", "luego",
    "antes", "anoche", "siempre", "nunca", "aquí", "allí", "ahí", "allá", "acá", "también",
    "tampoco", "actualmente", "finalmente", "además", "normalmente", "generalmente", NULL};
static const char *const FRONTED_PREP[] = {"en", "durante", "desde", "según", "tras", "por",
    "para", NULL};
static const char *const NP_PREP[] = {"de", "del", "sobre", "en", "para", "contra", "sin", NULL};
/* One person: "Ortega y Gasset", "Ramón y Cajal" */
static const char *const TWO_SURNAMES[] = {"ortega", "ramón", "menéndez", "salazar", "paz", NULL};
static const char *const AND[] = {"y", "e", NULL};
static const char *const QUE[] = {"que", NULL};
static const char *const CLAUSE[] = {"que", "como", "cuando", "donde", "si", "quien", "quienes", "cual",
    "cuales", "cuyo", "cuya", "cuyos", "cuyas", NULL};
static const char *const NO[] = {"no", NULL};
static const char *const NOT_VERB[] = {"estrella", NULL}; /* noun missing its NC reading */
/* Impersonal, or agreeing with what follows: "El problema que tenemos son los precios". */
static const char *const SKIP_VERB[] = {"ser", "parecer", "hacer", "suponer", "tratar",
    "bastar", "faltar", "convenir", "caber", "existir", "quedar", NULL};
static const char *const SAY[] = {"decir", "creer", "pensar", "opinar", "explicar", NULL};
static const char *const SABER[] = {"saber", NULL};
static const char *const DAR[] = {"dar", NULL};
static const char *const PODER[] = {"poder", NULL};
static const char *const SE[] = {"se", NULL};
static const char *const SER[] = {"ser", NULL};
static const char *const COPULA[] = {"ser", "estar", NULL};
static const char *const HABER[] = {"haber", NULL};
static const char *const NOT_PARTICIPLE[] = {"habido", "sido", "hecho", "parecido", NULL};

/* A common noun with that number, and nothing else; it can be a verb too if a determiner goes
 * before ("la suma", "la derivada"). */
static int noun_number_after(const ll_token *t, int det) {
    int num = NUM_NONE;
    if (is_capitalized(t) || strpbrk(t->text, "%0123456789")) return NUM_NONE; /* "el 5%" */
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (!p) continue;
        if ((p[0] == 'V' && !det) || strncmp(p, "NP", 2) == 0) return NUM_NONE;
        if (strncmp(p, "NC", 2) != 0 || strlen(p) < 4) continue;
        int n = p[3] == 'S' ? NUM_SG : p[3] == 'P' ? NUM_PL : NUM_NONE;
        if (n == NUM_NONE || (num != NUM_NONE && num != n)) return NUM_NONE;
        num = n;
    }
    return num;
}

static int noun_number(const ll_token *t) { return noun_number_after(t, 0); }

/* An adjective or participle that can go with a noun of that number, and is not a verb. */
static int is_adjective(const ll_token *t, int num) {
    int ok = 0, ordinal = has_pos(t, "AO"); /* "segunda" is a verb too */
    if (is_capitalized(t)) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (!p) continue;
        size_t n = strlen(p);
        char want = num == NUM_SG ? 'S' : 'P';
        if (p[0] == 'A' && n >= 5 && (p[4] == want || p[4] == 'N')) ok = 1;
        else if (p[0] == 'V' && n >= 6 && p[2] == 'P') ok |= p[5] == want;
        else if (p[0] == 'V' && !ordinal) return 0;
    }
    return ok;
}

/* The name of something: an object of the text (a formula), or a letter. */
static int is_symbol(const ll_token *t) {
    if (strcmp(t->text, "\xEF\xBF\xBC") == 0) return 1;
    size_t n = 0;
    for (const char *p = t->text; *p; p++) n += (*p & 0xC0) != 0x80;
    unsigned char c = (unsigned char)t->text[0];
    return n == 1 && (c >= 0xC3 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) && c < 0xE0 &&
           !word_in(t->text, NOT_SYMBOL);
}

/* Skips what can follow a noun of that number: "las rectas r y s paralelas". */
static size_t skip_after_noun(const ll_token *t, size_t n, size_t i, int num) {
    for (int c = 0; c < 4 && i < n; c++) {
        if (is_symbol(&t[i]) || is_adjective(&t[i], num)) i++;
        else if (num == NUM_PL && i + 1 < n && is_word(&t[i], AND) && is_symbol(&t[i + 1])) i += 2;
        else break;
    }
    return i;
}

/* Reads "los niños pequeños" from i. Returns the index after it, or 0. */
static size_t read_np(const ll_token *t, size_t n, size_t i, int *num, size_t *head) {
    if (i + 1 >= n) return 0;
    int det = NUM_NONE;
    if (is_word(&t[i], DET_SG) || is_word(&t[i], WHOSE_SG)) det = NUM_SG;
    else if (is_word(&t[i], DET_PL) || is_word(&t[i], WHOSE_PL)) det = NUM_PL;
    if (det == NUM_NONE) return 0;
    i++;
    if (i + 1 < n && noun_number_after(&t[i], 1) == NUM_NONE && is_adjective(&t[i], det)) i++;
    if (noun_number_after(&t[i], 1) != det) return 0;
    *head = i++;
    *num = det;
    return skip_after_noun(t, n, i, det);
}

static int is_person(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (p && strncmp(p, "NP", 2) == 0 && strlen(p) >= 6 && p[4] == 'S' && p[5] == 'P') return 1;
    }
    return 0;
}

static int is_finite(const ll_token *t) {
    if (is_capitalized(t)) return 0; /* "Dalai Lama" */
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (p && p[0] == 'V' && strlen(p) >= 6 && (p[2] == 'I' || p[2] == 'S')) return 1;
    }
    return 0;
}

static int is_only_verb(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (p && p[0] != 'V') return 0;
    }
    return 1;
}

/* The reading of a verb that can only be a third person with that number. */
static const ll_reading *third_person(const ll_token *t, int num) {
    const ll_reading *found = NULL;
    if (is_capitalized(t) || is_word(t, NOT_VERB)) return NULL;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (!p) continue;
        if (p[0] != 'V' || strlen(p) < 6) return NULL;
        if (p[2] == 'M') continue; /* "juega" is an imperative too */
        if (p[2] != 'I' && p[2] != 'S') return NULL;
        if (p[4] == '1' && p[5] == 'S') continue; /* "jugaba" */
        if (p[4] != '3' || p[5] != (num == NUM_SG ? 'S' : 'P')) return NULL;
        if (p[2] == 'S' && p[3] == 'P') return NULL; /* "que descanse" */
        if (!found) found = &t->readings[i];
    }
    return found;
}

/* Skips "que" and its clause, which has only one verb. Returns the index after the verb, and
 * in *limit the first token that cannot be part of the clause; 0 if it is not clear. */
static size_t read_relative(const ll_token *t, size_t n, size_t i, size_t *limit) {
    size_t verb = 0, k = i + 1;
    for (; k < n && k < i + 8; k++) {
        if (ll_native_is_punctuation_mark(t[k].text) || has_pos(&t[k], "C")) return 0;
        if (is_finite(&t[k]) && !has_pos(&t[k], "SP")) {
            verb = k++;
            break;
        }
    }
    if (!verb || !is_only_verb(&t[verb])) return 0; /* "las cosas que uno quiere" */
    while (k + 1 < n && is_word(&t[k], AND) && is_finite(&t[k + 1])) {
        if (!is_only_verb(&t[k + 1])) return 0;
        k += 2; /* los niños que viven y trabajan aquí... */
    }
    if (k < n && (has_lemma(&t[verb], SAY) || has_lemma(&t[verb], SKIP_VERB)) && is_finite(&t[k]))
        return 0; /* "las elecciones que se suponía iba a convocar" */
    size_t end = k;
    while (end < n && end < k + 9 && !ll_native_is_punctuation_mark(t[end].text) &&
           !has_pos(&t[end], "C") && !is_word(&t[end], CLAUSE) && !has_pos(&t[end], "PR") && !has_pos(&t[end], "PT"))
        end++;
    *limit = end;
    return k;
}

static int is_infinitive(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = real_pos(&t->readings[i]);
        if (p && p[0] == 'V' && strlen(p) >= 3 && p[2] == 'N') return 1;
    }
    return 0;
}

/* "gastarlo" */
static int has_object_enclitic(const ll_token *t) {
    static const char *const ends[] = {"rlo", "rla", "rlos", "rlas", NULL};
    size_t n = strlen(t->text);
    for (size_t i = 0; ends[i]; i++) {
        size_t e = strlen(ends[i]);
        if (n > e && strcmp(t->text + n - e, ends[i]) == 0) return is_infinitive(t);
    }
    return 0;
}

/* A fronted object can be followed by the real subject: "Una imagen similar
 * presentan los nuevos programas", "algo que escribe Mohammed". */
static int has_postverbal_subject(const ll_token *t, size_t n, size_t i, int vnum) {
    if (i + 1 >= n) return 0;
    size_t j = i + 1;
    int num2 = NUM_NONE;
    size_t head2 = 0;
    if (read_np(t, n, j, &num2, &head2) != 0 && num2 == vnum && num2 == NUM_PL) return 1;
    if (is_person(&t[j])) return 1;
    if (is_capitalized(&t[j])) {
        int known = 0;
        for (size_t r = 0; r < t[j].n_readings; r++) {
            const char *p = real_pos(&t[j].readings[r]);
            if (p && *p != '_') known = 1;
        }
        if (!known) return 1; /* unknown proper name, e.g. Mohammed */
    }
    return 0;
}

/* The adjective at i, or after an adverb, if it only has that number: "así polarizada". Else 0. */
static size_t predicate_adjective(const ll_token *t, size_t n, size_t i, int num) {
    if (i + 1 < n && !is_adjective(&t[i], num) && (is_word(&t[i], ADVERB) || has_pos(&t[i], "R"))) i++;
    if (i >= n || has_pos(&t[i], "D") || has_pos(&t[i], "P") || !is_adjective(&t[i], num)) return 0;
    return is_adjective(&t[i], num == NUM_SG ? NUM_PL : NUM_SG) ? 0 : i; /* "gratis" */
}

/* "ser" can agree with what follows ("El problema son los precios"), so the verb is only wrong
 * when what follows has the number of the subject: "la función son continua", "la curva son una
 * recta". */
static int predicate_agrees(const ll_token *t, size_t n, size_t i, int num) {
    if (predicate_adjective(t, n, i, num)) return 1;
    if (i < n && is_word(&t[i], ADVERB)) i++;
    if (i >= n) return 0;
    int num2 = NUM_NONE;
    size_t head = 0, e = read_np(t, n, i, &num2, &head);
    if (e == 0) return num == NUM_PL && noun_number_after(&t[i], 1) == NUM_PL; /* "es números complejos" */
    if (num2 != num) return 0;
    /* "El resultado son el testimonio y las fotos" */
    for (size_t k = e; num == NUM_SG && k + 1 < n && !is_finite(&t[k]); k++) {
        if (strcmp(t[k].text, ",") != 0 && ll_native_is_punctuation_mark(t[k].text)) break;
        if ((is_word(&t[k], AND) || strcmp(t[k].text, ",") == 0) && has_pos(&t[k + 1], "D")) return 0;
    }
    /* "El resultado son una serie de problemas", but "la mitad del total", "un número positivo" */
    if (!has_lemma(&t[head], COLLECTIVE) || (e < n && strcmp(t[e].text, "del") == 0)) return 1;
    return e < n && is_word(&t[e], OF) ? e + 1 < n && is_word(&t[e + 1], DET_SG) : e > head + 1;
}

/* The subject has the number num: does the verb group at i have the other one?
 * only_copula: any verb but "ser" and "estar" is left alone. */
static int check_verb(ll_language *lang, ll_rule *rule, const ll_token *t, size_t n, size_t i,
                      int num, int only_copula, ll_rule_match_vec *out) {
    for (int a = 0; a < 3 && i < n; a++) {
        if (is_word(&t[i], NO) || is_word(&t[i], ADVERB)) i++;
        else break;
    }
    for (int c = 0; c < 2 && i < n && is_word(&t[i], CLITIC); c++) i++;
    if (i >= n || is_word(&t[i], OBJECT_CLITIC)) return 0; /* "Los precios los fija ella" */
    int target_num = num == NUM_SG ? NUM_PL : NUM_SG;
    const ll_reading *r = third_person(&t[i], target_num);
    if (!r || !r->lemma || (only_copula && !has_lemma(&t[i], COPULA))) return 0;
    if (only_copula || has_lemma(&t[i], SER) ? !predicate_agrees(t, n, i + 1, num) : has_lemma(&t[i], SKIP_VERB))
        return 0;
    if (has_postverbal_subject(t, n, i, target_num)) return 0;
    /* "que si alguna falencia tenían, ya..." (fronted object, omitted subject) */
    if (target_num == NUM_PL && i + 1 < n && strcmp(t[i + 1].text, ",") == 0) return 0;
    int se = is_word(&t[i - 1], SE);
    if (se && has_lemma(&t[i], SABER)) return 0;
    if (i + 1 < n) {
        const ll_token *next = &t[i + 1];
        /* "cuyo territorio estaban penetrando" */
        if (only_copula && has_pos(next, "VMG")) return 0;
        /* impersonal "se encontró que", "se dice que"... */
        if (se && is_word(next, QUE)) return 0;
        /* the subject goes after the verb: "se formaran una serie de...", "dice mi madre" */
        if (has_pos(next, "D") && (se || has_lemma(&t[i], SAY))) return 0;
        /* "las políticas interna e internacional" */
        if (is_word(next, AND) && i + 2 < n && has_pos(&t[i + 2], "A")) return 0;
        /* "dar forma a", "una tasa fija son" */
        if (has_lemma(&t[i - 1], DAR) || (is_finite(next) && is_only_verb(next))) return 0;
        if (num == NUM_SG && has_object_enclitic(next)) return 0; /* "El dinero pueden gastarlo" */
        /* "Las obras está previsto que terminen" */
        if (num == NUM_PL && i + 2 < n && has_lemma(&t[i], COPULA) && is_word(&t[i + 2], QUE)) return 0;
        /* "Las reglas depende de vos cambiarlas" */
        for (size_t k = i + 1; num == NUM_PL && k < n && k < i + 6; k++) {
            size_t len = strlen(t[k].text);
            if (ll_native_is_punctuation_mark(t[k].text)) break;
            if (len > 1 && t[k].text[len - 1] == 's' && has_object_enclitic(&t[k])) return 0;
        }
        /* "puede que", "se puede ver que" */
        if (is_word(next, QUE) && has_lemma(&t[i], PODER)) return 0;
        if (se && i + 2 < n && is_infinitive(next) && is_word(&t[i + 2], QUE)) return 0;
        /* a surname: "el informe van Velzen" */
        if (strcmp(t[i].text, "van") == 0 && (is_capitalized(next) || is_word(next, NP_PREP))) return 0;
    }
    if (has_lemma(&t[i], HABER) &&
        (i + 1 >= n || !has_pos(&t[i + 1], "VMP") || is_word(&t[i + 1], NOT_PARTICIPLE)))
        return 0;
    /* "El problema deben ser los precios" */
    size_t inf = i + 1 < n && strcmp(t[i + 1].text, "a") == 0 ? i + 2 : i + 1; /* "van a ser" */
    if (inf < n && is_infinitive(&t[inf]) && has_lemma(&t[inf], SKIP_VERB)) return 0;
    char tag[16];
    if (strlen(r->pos) >= sizeof(tag)) return 0;
    strcpy(tag, r->pos);
    tag[5] = num == NUM_SG ? 'S' : 'P';
    ll_strvec forms = {0};
    ll_synth_forms(&lang->synth, r->lemma, tag, 0, &forms);
    int rc = 0;
    /* The match takes the adjective too, so that it wins over the rules that would change it to
     * agree with the wrong verb: "los vectores es perpendiculares". */
    size_t last = has_lemma(&t[i], COPULA) ? predicate_adjective(t, n, i + 1, num) : 0;
    if (last == 0) last = i;
    for (size_t f = 0; last > i && f < forms.n && rc == 0; f++) {
        size_t len = strlen(forms.items[f]) + 1;
        for (size_t k = i + 1; k <= last; k++) len += strlen(t[k].text) + 1;
        char *full = (char *)malloc(len);
        if (!full) {
            rc = -1;
            break;
        }
        strcpy(full, forms.items[f]);
        for (size_t k = i + 1; k <= last; k++) strcat(strcat(full, " "), t[k].text);
        free(forms.items[f]);
        forms.items[f] = full;
    }
    if (forms.n > 0 && rc == 0)
        rc = ll_native_push_match(
            out, rule, t[i].start, t[last].end,
            num == NUM_SG ? "El sujeto está en singular: el verbo también debe ir en singular."
                          : "El sujeto está en plural: el verbo también debe ir en plural.",
            "Concordancia", (const char *const *)forms.items, forms.n);
    ll_strvec_free(&forms);
    return rc;
}

/* Reads "del sólido", "sobre la mesa", "de orden n", "a lo largo de la curva" from i. Returns the
 * index after it, or 0. *bare: it has no determiner. */
static size_t read_complement(const ll_token *t, size_t n, size_t i, int *bare) {
    int num;
    size_t head;
    *bare = 0;
    if (i + 4 < n && is_word(&t[i], (const char *const[]){"a", NULL}) && strcmp(t[i + 1].text, "lo") == 0 &&
        strcmp(t[i + 2].text, "largo") == 0 && is_word(&t[i + 3], OF))
        i += 3;
    while (i + 1 < n && has_pos(&t[i], "LOC_PREP") && has_pos(&t[i + 1], "LOC_PREP")) i++; /* "en el interior de" */
    if (i + 1 >= n) return 0;
    if (strcmp(t[i].text, "del") != 0) {
        size_t e = read_np(t, n, i + 1, &num, &head);
        if (e != 0) return e;
        *bare = 1;
        if (is_symbol(&t[i + 1])) return i + 2;
    }
    num = noun_number(&t[i + 1]);
    if (num == NUM_NONE || (!*bare && num != NUM_SG)) return 0;
    return skip_after_noun(t, n, i + 2, num);
}

/* Reads a subject that starts at i. initial: nothing goes before it in the sentence. */
static int check_subject(ll_language *lang, ll_rule *rule, const ll_token *t, size_t n, size_t i,
                         int initial, ll_rule_match_vec *out) {
    int num = NUM_NONE, num2 = NUM_NONE;
    size_t head = 0, head2 = 0;
    size_t k = read_np(t, n, i, &num, &head);
    if (k == 0) { /* Juan y María */
        if (i + 3 < n && is_person(&t[i]) && !is_word(&t[i], TWO_SURNAMES) && is_word(&t[i + 1], AND) && is_person(&t[i + 2]) &&
            !is_capitalized(&t[i + 3]))
            return check_verb(lang, rule, t, n, i + 3, NUM_PL, 0, out);
        return 0;
    }
    if (k >= n || has_lemma(&t[head], NOT_SUBJECT)) return 0;
    /* "cuyo uso recomiendan los médicos": the noun is often the object */
    int only_copula = is_word(&t[i], WHOSE_SG) || is_word(&t[i], WHOSE_PL);
    if (is_word(&t[k], AND)) { /* mi hermano y mi hermana, los niños y las niñas */
        if (k + 1 < n && is_person(&t[k + 1]))
            return check_verb(lang, rule, t, n, k + 2, NUM_PL, 0, out);
        if (k + 1 < n) {
            size_t e = read_np(t, n, k + 1, &num2, &head2);
            if (e != 0) {
                if (is_word(&t[k + 1], EACH)) return 0; /* "cada brisa y cada hoja significaba algo" */
                if (has_lemma(&t[head2], NOT_SUBJECT)) return 0;
                return check_verb(lang, rule, t, n, e, NUM_PL, 0, out);
            }
            if (num == NUM_PL && noun_number(&t[k + 1]) == NUM_PL &&
                !has_lemma(&t[k + 1], NOT_SUBJECT)) {
                size_t e2 = k + 2; /* alumnos y alumnas */
                if (e2 < n && is_adjective(&t[e2], NUM_PL)) e2++;
                return check_verb(lang, rule, t, n, e2, NUM_PL, 0, out);
            }
        }
        return 0;
    }
    if (num == NUM_SG && has_lemma(&t[head], COLLECTIVE)) {
        /* "La mayoría son buenos" is right, but "la masa del péndulo son despreciable" is not */
        int bare;
        while (k < n && is_word(&t[k], OF) && (k = read_complement(t, n, k, &bare)) != 0) {}
        if (k == 0 || k + 1 >= n || !has_lemma(&t[k], COPULA) || !predicate_adjective(t, n, k + 1, num)) return 0;
        return check_verb(lang, rule, t, n, k, num, 1, out);
    }
    if (is_word(&t[k], QUE)) {
        size_t limit = 0, v = read_relative(t, n, k, &limit);
        if (v == 0) return 0;
        for (; v < limit; v++) {
            if (!is_finite(&t[v])) continue;
            size_t s = v; /* back to the pronouns of the verb */
            while (s > k + 2 && (is_word(&t[s - 1], CLITIC) || is_word(&t[s - 1], OBJECT_CLITIC) ||
                                 is_word(&t[s - 1], NO)))
                s--;
            return check_verb(lang, rule, t, n, s, num, only_copula, out);
        }
        return 0;
    }
    int complement = 0, named = 0;
    for (size_t c = head; c < k; c++) named |= is_symbol(&t[c]);
    /* "la intersección de la superficie con el plano": after the first one, only what is safe */
    for (int c = 0; c < 4 && k < n; c++) {
        int bare = 0;
        int locution = has_pos(&t[k], "LOC_PREP");
        if (!is_word(&t[k], NP_PREP) && !is_word(&t[k], OTHER_PREP) && !locution) break;
        if (c > 0 || !is_word(&t[k], NP_PREP) || locution) only_copula = 1;
        complement = 1;
        k = read_complement(t, n, k, &bare);
        if (k == 0) return 0;
        if (bare) only_copula = 1;
    }
    /* Simple subjects at the start belong to SUJETO_VERBO_NUMERO; adverbs, "ser", names and
     * determiners it does not know are handled here. */
    if (initial && !complement && !named && !(k < n && is_word(&t[k], ADVERB)) && is_word(&t[i], XML_DET))
        only_copula = 1;
    return check_verb(lang, rule, t, n, k, num, only_copula, out);
}

static int agreement_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n,
                           const char *text, ll_rule_match_vec *out) {
    (void)text;
    size_t i = 1, before = out->n;
    if (i < n && is_word(&t[i], OPENING)) i++;
    int initial = 1;
    if (i + 2 < n && strcmp(t[i + 1].text, ")") == 0 && strlen(t[i].text) <= 3) { /* "b) La curva..." */
        i += 2;
        initial = 0;
    }
    if (i < n && is_word(&t[i], CONNECTOR)) i++;
    if (i >= n) return 0;
    if (check_subject(lang, rule, t, n, i, initial, out) != 0) return -1;
    if (out->n > before) return 0;

    /* "Ayer los niños...", "En la plaza los chicos..." */
    size_t f = 0;
    if (is_word(&t[i], FRONTED)) {
        f = i + 1;
    } else if (is_word(&t[i], FRONTED_PREP)) {
        int num;
        size_t head;
        f = read_np(t, n, i + 1, &num, &head);
    }
    if (f && f < n) {
        if (strcmp(t[f].text, ",") == 0) f++;
        if (check_subject(lang, rule, t, n, f, 0, out) != 0) return -1;
        if (out->n > before) return 0;
    }

    /* "Por el teorema anterior, los segmentos..." */
    if (has_pos(&t[i], "SP")) {
        size_t c = i + 1;
        while (c < n && strcmp(t[c].text, ",") != 0 && !is_finite(&t[c])) c++;
        if (c + 1 < n && strcmp(t[c].text, ",") == 0 && c + 1 != f) {
            if (check_subject(lang, rule, t, n, c + 1, 0, out) != 0) return -1;
            if (out->n > before) return 0;
        }
    }

    /* "Creo que los vecinos...", "... porque los vecinos..." */
    for (size_t k = i + 1; k + 2 < n; k++) {
        int whose = is_word(&t[k], WHOSE_SG) || is_word(&t[k], WHOSE_PL);
        int que = is_word(&t[k], QUE) && (has_pos(&t[k - 1], "V") || is_word(&t[k - 1], BEFORE_QUE));
        if (whose && has_pos(&t[k - 1], "SP")) continue; /* "en cuyas manos está su destino" */
        if (!que && !whose && !is_word(&t[k], SUBORDINATOR)) continue;
        if (check_subject(lang, rule, t, n, whose ? k : k + 1, 0, out) != 0) return -1;
    }
    return 0;
}

int ll_spanish_native_rules_init(ll_language *lang, const char *lang_code, char *err, size_t errsz) {
    if (!lang || !lang_code || strcmp(lang_code, "es") != 0) return 0;
    return ll_native_add_rule(lang, "SUJETO_VERBO_CONCORDANCIA",
                              "sujeto y verbo con distinto número (sujeto complejo)", "GRAMMAR",
                              "Gramática", "grammar", NULL, 0, 0, agreement_match, NULL, NULL, NULL,
                              err, errsz);
}
