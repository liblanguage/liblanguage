#include "core/internal.h"
#include "core/filter_util.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Generic LanguageTool Java rules shared across language packs, implemented
 * natively in C: DOUBLE_PUNCTUATION (DoublePunctuationRule),
 * WHITESPACE_RULE (MultipleWhitespaceRule),
 * UPPERCASE_SENTENCE_START (UppercaseSentenceStartRule) and
 * SENTENCE_WHITESPACE (SentenceWhitespaceRule). */

typedef struct {
    const char *punct_cat;
    const char *comma_desc;
    const char *comma_space_before;
    const char *comma_missing_space;
    const char *comma_after_open;
    const char *comma_before_close;
    const char *comma_before_dot;
    const char *comma_quotes;
    const char *punct_para_desc;
    const char *punct_para_msg;
    const char *dp_desc;
    const char *dp_dot;
    const char *dp_dot_short;
    const char *dp_comma;
    const char *dp_comma_short;
    const char *dp_url;
    const char *typography_cat;
    const char *ws_msg;
    const char *ws_desc;
    const char *casing_cat;
    const char *upper_msg;
    const char *upper_short;
    const char *upper_desc;
    const char *upper_url;
    const char *sent_ws_msg;  /* NULL when the rule is not enabled */
    const char *sent_ws_desc;
    const char *sent_ws_number_msg; /* after a sentence that ends with a number */
    const char *comma_url;
    int comma_quotes_off; /* French constructs CommaWhitespaceRule with false */
} generic_msgs;

static const generic_msgs MSGS_ES = {
    .comma_desc = "Espacios en blanco antes de coma y antes/después de paréntesis",
    .comma_space_before = "Se deja un espacio después de coma y nunca antes del signo ortográfico.",
    .comma_missing_space = "Deje un espacio después de coma.",
    .comma_after_open = "No se deja un espacio después de un paréntesis izquierdo.",
    .comma_before_close = "No se deja un espacio antes de un paréntesis derecho.",
    .comma_before_dot = "No se deja un espacio antes del punto.",
    .comma_quotes = "No se deja un espacio a ambos lados de las comillas.",
    .punct_cat = "Puntuación",
    .dp_desc = "Dos puntos o comas consecutivos",
    .dp_dot = "Dos puntos consecutivos",
    .dp_dot_short = "Dos puntos consecutivos",
    .dp_comma = "Dos comas consecutivas",
    .dp_comma_short = "Dos comas consecutivas",
    .typography_cat = "Tipografía",
    .ws_msg = "Posible error tipográfico: múltiples espacios en blanco",
    .ws_desc = "Múltiples espacios en blanco (formato incorrecto)",
    .casing_cat = "Mayúsculas y minúsculas",
    .upper_msg = "Esta frase no empieza con mayúscula.",
    .upper_short = "Mayúsculas y minúsculas",
    .upper_desc = "Comprobar si la frase empieza con una letra mayúscula",
};

static const generic_msgs MSGS_GL = {
    .comma_desc = "Uso de espazos en branco diante dunha coma ou antes/despois de paréntese",
    .comma_space_before = "Poña un espazo en branco despois da coma, pero nunca antes.",
    .comma_missing_space = "Poña un espazo detrás da coma.",
    .comma_after_open = "Non deixe espazos detrás da paréntese de apertura.",
    .comma_before_close = "Non deixe espazos antes da paréntese de peche.",
    .comma_before_dot = "Non poña espazos antes dun punto.",
    .comma_quotes = "Non poña un espazo a ambos os lados dunhas aspas.",
    .punct_para_desc = "Sen signo de puntuación ao final do parágrafo",
    .punct_para_msg = "Engada un signo de puntuación ao final do parágrafo.",
    .punct_cat = "Puntuación",
    .dp_desc = "Uso de dous puntos ou comas consecutivos",
    .dp_dot = "Dous puntos consecutivos",
    .dp_dot_short = "Dous puntos consecutivos",
    .dp_comma = "Dúas comas consecutivas",
    .dp_comma_short = "Dúas comas consecutivas",
    .typography_cat = "Tipografía",
    .ws_msg = "Posíbel erro tipográfico: repetiu un espazo en branco",
    .ws_desc = "Repetición de espazos en branco (erro de formato)",
    .casing_cat = "Maiúsculas e minúsculas",
    .upper_msg = "Esta oración non comeza cunha letra maiúscula.",
    .upper_short = "Maiúsculas e minúsculas",
    .upper_desc = "Comproba que unha oración comece con maiúscula",
    .sent_ws_msg = "Engada un espazo entre oracións.",
    .sent_ws_desc = "Falta un espazo entre oracións",
};

static const generic_msgs MSGS_IT = {
    .comma_desc = "Utilizzo dello spazio prima della virgola e prima/dopo le parentesi",
    .comma_space_before = "Inserire lo spazio dopo la virgola e non prima",
    .comma_missing_space = "Inserire uno spazio dopo la virgola",
    .comma_after_open = "Non inserire lo spazio dopo l'apertura di parentesi",
    .comma_before_close = "Non inserire lo spazio dopo la chiusura di parentesi",
    .comma_before_dot = "Non inserire lo spazio dopo il punto a capo",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .punct_cat = "Punteggiatura",
    .dp_desc = "Doppia battitura di punti o di virgole",
    .dp_dot = "Due punti consecutivi",
    .dp_dot_short = "Due punti consecutivi",
    .dp_comma = "Due virgole consecutive",
    .dp_comma_short = "Due virgole consecutive",
    .typography_cat = "Tipografia",
    .ws_msg = "Probabile errore: ripetizione di spazio",
    .ws_desc = "Ripetizione dello spazio (brutta formattazione)",
    .casing_cat = "Uso delle maiuscole",
    .upper_msg = "Questa frase non inizia con una maiuscola",
    .upper_short = "Uso delle maiuscole",
    .upper_desc = "Controlla che la frase inizi con una maiuscola",
};

static const generic_msgs MSGS_DA = {
    .comma_desc = "Mellemrum før komma og før/efter parenteser",
    .comma_space_before = "Indsæt ikke et mellemrum før komma, men efter det.",
    .comma_missing_space = "Indsæt et mellemrum efter kommaet",
    .comma_after_open = "Indsæt ikke et mellemrum efter parentesbegynd",
    .comma_before_close = "Indsæt ikke et mellemrum før parentesslut",
    .comma_before_dot = "Indsæt ikke et mellemrum før punktum",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .punct_cat = "Tegnsætning",
    .dp_desc = "To på hinanden følgende punktummer eller kommaer",
    .dp_dot = "To på hinanden følgende punktummer",
    .dp_dot_short = "To på hinanden følgende punktummer",
    .dp_comma = "To på hinanden følgende kommaer",
    .dp_comma_short = "To på hinanden følgende kommaer",
    .typography_cat = "Typografi",
    .ws_msg = "Mulig slåfejl: du har gentaget et mellemrum",
    .ws_desc = "Gentagende mellemrum (dårlig formatering)",
    .casing_cat = "STORE/små bogstaver",
    .upper_msg = "Denne sætning starter ikke med et stort begyndelsesbogstav",
    .upper_short = "STORE/små bogstaver",
    .upper_desc = "Kontroller at sætningen starter med et stort begyndelsesbogstav",
};

static const generic_msgs MSGS_SK = {
    .comma_desc = "Použitie medzery pred čiarkou a pred/za zátvorkami",
    .comma_space_before = "Vložte medzeru za čiarku, ale nie pred čiarku",
    .comma_missing_space = "Vložte medzeru za čiarku",
    .comma_after_open = "Nevložiť medzeru za otváraciu zátvorku",
    .comma_before_close = "Nedávajte medzeru pred ukončovaciu zátvorku",
    .comma_before_dot = "Nedávajte medzeru pred bodku",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .punct_cat = "Interpunkcia",
    .dp_desc = "Použitie dvoch za sebou idúcich bodiek alebo čiarok",
    .dp_dot = "Dve po sebe idúce bodky",
    .dp_dot_short = "Dve za sebou idúce bodky",
    .dp_comma = "Dve po sebe idúce čiarky",
    .dp_comma_short = "Dve za sebou idúce čiarky",
    .typography_cat = "Typografia",
    .ws_msg = "Možný preklep: zopakovali ste \"biely znak\" (whitespace)",
    .ws_desc = "Opakovanie \"bielych znakov\" napr. medzier (zlé formátovanie)",
    .casing_cat = "Veľké a malé písmená",
    .upper_msg = "Táto veta nezačína s veľkým písmenom",
    .upper_short = "Veľké a malé písmená",
    .upper_desc = "Skontrolujte, či veta začína veľkými počiatočnými písmenami",
};

static const generic_msgs MSGS_RO = {
    .punct_cat = "Punctuation",
    .comma_desc = "Spații puse înainte de virgulă sau înainte/după paranteze",
    .comma_space_before = "Pune un spațiu după virgulă, dar nu înainte de virgulă",
    .comma_missing_space = "Puneți un spațiu după virgulă",
    .comma_after_open = "Nu puneți spațiu după deschiderea parantezei",
    .comma_before_close = "Nu puneți spațiu după închiderea parantezei",
    .comma_before_dot = "Nu puneți spațiu înainte de punct",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .dp_desc = "S-au folosit două puncte sau virgule consecutive",
    .dp_dot = "Două puncte consecutive",
    .dp_dot_short = "Două puncte consecutive",
    .dp_comma = "Două virgule consecutive",
    .dp_comma_short = "Două virgule consecutive",
    .typography_cat = "Typography",
    .ws_msg = "Posibiă greșeală: ați repetat un spațiu",
    .ws_desc = "Spațiu repetat (formatare greșită)",
    .casing_cat = "Capitalizare",
    .upper_msg = "Propoziția nu începe cu literă mare",
    .upper_short = "Capitalizare",
    .upper_desc = "Verifică dacă propoziția începe cu literă mare",
};

static const generic_msgs MSGS_EN = {
    .comma_desc = "Use of whitespace before comma and before/after parentheses",
    .comma_space_before = "Put a space after the comma, but not before the comma.",
    .comma_missing_space = "Put a space after the comma.",
    .comma_after_open = "Don't put a space after the opening parenthesis.",
    .comma_before_close = "Don't put a space before the closing parenthesis.",
    .comma_before_dot = "Don't put a space before the full stop.",
    .comma_quotes = "Don't put a space on both sides of a quote symbol.",
    .punct_para_desc = "No punctuation mark at the end of paragraph",
    .punct_para_msg = "Please add a punctuation mark at the end of paragraph.",
    .punct_cat = "Punctuation",
    .dp_desc = "Use of two consecutive dots or commas",
    .dp_dot = "Two consecutive dots",
    .dp_dot_short = "Two consecutive dots",
    .dp_comma = "Two consecutive commas",
    .dp_comma_short = "Two consecutive commas",
    .dp_url = "https://languagetool.org/insights/post/punctuation-guide/#what-are-periods",
    .typography_cat = "Typography",
    .ws_msg = "Possible typo: you repeated a whitespace",
    .ws_desc = "Whitespace repetition (bad formatting)",
    .casing_cat = "Capitalization",
    .upper_msg = "This sentence does not start with an uppercase letter.",
    .upper_short = "Capitalization",
    .upper_desc = "Checks that a sentence starts with an uppercase letter",
    .upper_url = "https://languagetool.org/insights/post/spelling-capital-letters/",
    .sent_ws_msg = "Add a space between sentences.",
    .sent_ws_desc = "Missing space between sentences",
};

static const generic_msgs MSGS_FR = {
    .comma_desc = "Espace devant « , », « ) » ou après « ( »",
    .comma_space_before = "Insérez une espace après la virgule et non avant.",
    .comma_missing_space = "Insérez une espace après la virgule.",
    .comma_after_open = "Ne placez pas d'espace après une parenthèse ouvrante.",
    .comma_before_close = "Ne placez pas d'espace avant une parenthèse fermante.",
    .comma_before_dot = "Ne placez pas d'espace avant le point.",
    .comma_quotes = "Ne placez pas des espaces autour des guillemets.",
    .punct_cat = "Ponctuation",
    .dp_desc = "Deux virgules ou points consécutifs",
    .dp_dot = "Deux points consécutifs",
    .dp_dot_short = "Deux points consécutifs",
    .dp_comma = "Deux virgules consécutives",
    .dp_comma_short = "Deux virgules consécutives",
    .typography_cat = "Typographie",
    .ws_msg = "Faute de frappe possible : une espace est répétée",
    .ws_desc = "Plusieurs espaces vides (mauvais format)",
    .casing_cat = "Majuscules",
    .upper_msg = "Cette phrase ne commence pas par une majuscule.",
    .upper_short = "Majuscules",
    .upper_desc = "Absence de majuscule en début de phrase",
    .sent_ws_msg = "Ajoutez une espace entre les phrases.",
    .sent_ws_desc = "Espace manquante entre les phrases",
    .comma_quotes_off = 1,
};

static const generic_msgs MSGS_AST = {
    .comma_desc = "Espaciu enantes de coma y enantes/depués de paréntesis",
    .comma_space_before = "Pon un espaciu depués de la coma, pero non enantes",
    .comma_missing_space = "Pon un espaciu depués d'una coma",
    .comma_after_open = "Nun pongas un espaciu depués d'abrir paréntesis",
    .comma_before_close = "Nun pongas un espaciu enantes de zarrar paréntesis",
    .comma_before_dot = "Nun pongas un espaciu enantes del puntu",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .punct_cat = "Puntuación",
    .dp_desc = "Usu de dos puntos o comes siguíos",
    .dp_dot = "Dos puntos siguíos",
    .dp_dot_short = "Dos puntos siguíos",
    .dp_comma = "Dos comes siguíes",
    .dp_comma_short = "Dos comes siguíes",
    .typography_cat = "Tipografía",
    .ws_msg = "Posible error: repitisti un espaciu",
    .ws_desc = "Repetición d'espacios",
    .casing_cat = "Mayúscules y minúscules",
    .upper_msg = "Esta frase nun entama con mayúscules",
    .upper_short = "Mayúscules y minúscules",
    .upper_desc = "Comprueba qu'una frase entame con mayúscules",
};

static const generic_msgs MSGS_BR = {
    .comma_desc = "Spasoù 'zo dirak ar skejoù «\xC2\xA0,\xC2\xA0» ha dirak pe war-lerc'h ar "
                  "c'hromelloù «\xC2\xA0(\xC2\xA0, \xC2\xA0)\xC2\xA0»",
    .comma_space_before = "Lakait ar spas war-lerc'h ar skej, ha neket dirazañ",
    .comma_missing_space = "Lakait ur spas goude ar skej",
    .comma_after_open = "Na lakait ket ur spas goude ur gromell digeriñ: \"(\"",
    .comma_before_close = "Na lakait ket ur spas goude ur gromell serriñ: \")\"",
    .comma_before_dot = "Na lakait ur spas dirak ur pik: \".\"",
    .comma_quotes = "Na lakait ket ur spas en daou du d'un arouezenn venegiñ",
    .punct_cat = "Poentadur",
    .dp_desc = "Daou skej pe daou bik diouzh renk",
    .dp_dot = "Daou bik diouzh renk",
    .dp_dot_short = "Daou bik diouzh renk",
    .dp_comma = "Daou skej diouzh renk",
    .dp_comma_short = "Daou skej diouzh renk",
    .typography_cat = "Lizherennerezh",
    .ws_msg = "Fazi bizskrivañ posupl: daou spas ho peus lakaet",
    .ws_desc = "Spas-gwenn doublet (furmad fall)",
    .casing_cat = "Pennlizherennoù",
    .upper_msg = "Ne grog ket ar frazenn-mañ gant ur bennlizherenn",
    .upper_short = "Pennlizherennoù",
    .upper_desc = "Gwiriañ a ra ma krog ur frazenn gant ur bennlizherenn",
    .sent_ws_msg = "Ouzhpennañ ur spas etre ar frazennoù",
    .sent_ws_desc = "Ur spas a vank etre ar frazennoù",
};

static const generic_msgs MSGS_PT_BR = {
    .punct_cat = "Acentuação",
    .comma_desc = "Uso de espaços em branco antes da vírgula e antes/depois de parênteses",
    .comma_space_before = "Insira um espaço depois da vírgula, mas não antes dela",
    .comma_missing_space = "Insira um espaço depois da vírgula",
    .comma_after_open = "Não insira um espaço depois de abrir parênteses",
    .comma_before_close = "Não insira um espaço antes de fechar parênteses",
    .comma_before_dot = "Não insira um espaço antes do ponto final.",
    .comma_quotes = "Não coloque um espaço em ambos os lados de um símbolo de citação",
    .punct_para_desc = "Final de parágrafo sem sinal de pontuação",
    .punct_para_msg = "Considere pontuar o final do parágrafo.",
    .dp_desc = "Uso de 2 pontos ou vírgulas consecutivos",
    .dp_dot = "Dois pontos consecutivos",
    .dp_dot_short = "Dois pontos consecutivos",
    .dp_comma = "Duas vírgulas consecutivas",
    .dp_comma_short = "Duas vírgulas consecutivas",
    .typography_cat = "Tipografia",
    .ws_msg = "Possível erro de escrita: você repetiu um espaço em branco",
    .ws_desc = "Repetição de espaço em branco (formatação incorreta)",
    .casing_cat = "Maiúsculo / Minúsculo",
    .upper_msg = "Esta frase não inicia com um letra maiúscula",
    .upper_short = "Maiúsculo / Minúsculo",
    .upper_desc = "Verifica que a frase inicia com uma letra em maiúsculo",
    .sent_ws_msg = "Adicionar um espaço entre as frases",
    .sent_ws_desc = "Espaço ausente entre as frases",
};

static const generic_msgs MSGS_PT_PT = {
    .punct_cat = "Pontuação",
    .comma_desc = "Espaços junto a vírgulas e parênteses",
    .comma_space_before = "Coloque um espaço após a vírgula, e não antes",
    .comma_missing_space = "Coloque um espaço após a vírgula",
    .comma_after_open = "Não coloque um espaço depois de abrir parênteses",
    .comma_before_close = "Não coloque um espaço antes de fechar parênteses",
    .comma_before_dot = "Não coloque um espaço antes do ponto final",
    .comma_quotes = "Don't put a space on both sides of a quote symbol",
    .punct_para_desc = "Falta de pontuação final no final do parágrafo",
    .punct_para_msg = "Adicione pontuação final ao fim do parágrafo.",
    .dp_desc = "Pontuação duplicada",
    .dp_dot = "Dois pontos consecutivos",
    .dp_dot_short = "Dois pontos consecutivos",
    .dp_comma = "Duas vírgulas consecutivas",
    .dp_comma_short = "Duas vírgulas consecutivas",
    .typography_cat = "Tipografia",
    .ws_msg = "Possível erro: repetiu um espaço",
    .ws_desc = "Espaços em branco múltiplos",
    .casing_cat = "Capitalização",
    .upper_msg = "Esta frase não começa com maiúscula.",
    .upper_short = "Capitalização",
    .upper_desc = "Capitalização da frase",
    .sent_ws_msg = "Adicione um espaço entre as frases",
    .sent_ws_desc = "Falta um espaço entre as frases",
};

static const generic_msgs MSGS_DE = {
    .comma_desc = "Leerzeichen vor/hinter Kommas und Klammern",
    .comma_space_before = "Nur hinter einem Komma steht ein Leerzeichen, aber nicht davor.",
    .comma_missing_space = "Hinter einem Komma sollte ein Leerzeichen stehen.",
    .comma_after_open = "Hinter einer öffnenden Klammer wird kein Leerzeichen eingefügt.",
    .comma_before_close = "Vor einer schließenden Klammer wird kein Leerzeichen eingefügt.",
    .comma_before_dot = "Vor dem Punkt sollte kein Leerzeichen stehen.",
    .comma_quotes =
        "Ein Leerzeichen sollte nicht auf beiden Seiten eines Anführungszeichens stehen.",
    .comma_url = "https://languagetool.org/insights/de/beitrag/grammatik-leerzeichen/"
                 "#fehler-1-leerzeichen-vor-und-nach-satzzeichen",
    .punct_para_desc = "Kein Satzzeichen am Ende des Absatzes",
    .punct_para_msg = "Bitte ein Satzzeichen am Ende des Absatzes einfügen.",
    .punct_cat = "Zeichensetzung",
    .dp_desc = "Zwei aufeinanderfolgende Kommas oder Punkte",
    .dp_dot = "Zwei aufeinander folgende Punkte. Auch wenn ein Satz mit einer Abkürzung endet, "
              "endet er nur mit einem Punkt (§103 Regelwerk).",
    .dp_dot_short = "Zwei aufeinanderfolgende Punkte",
    .dp_comma = "Zwei aufeinanderfolgende Kommas",
    .dp_comma_short = "Zwei aufeinanderfolgende Kommas",
    .dp_url = "https://dict.leo.org/grammatik/deutsch/Rechtschreibung/Amtlich/Interpunktion/"
              "pgf101-105.html#grammarpgf103",
    .typography_cat = "Typografie",
    .ws_msg = "Möglicher Tippfehler: mehr als ein Leerzeichen hintereinander",
    .ws_desc = "Wiederholung von Leerzeichen",
    .casing_cat = "Groß-/Kleinschreibung",
    .upper_msg = "Dieser Satz fängt nicht mit einem großgeschriebenen Wort an.",
    .upper_short = "Groß-/Kleinschreibung",
    .upper_desc = "Großschreibung am Satzanfang",
    .upper_url = "https://languagetool.org/insights/de/beitrag/gross-klein-schreibung-"
                 "rechtschreibung/#1-satzanf%C3%A4nge-schreiben-wir-gro%C3%9F",
    .sent_ws_msg = "Fügen Sie zwischen Sätzen ein Leerzeichen ein.",
    .sent_ws_number_msg = "Fügen Sie nach Ordnungszahlen (1., 2. usw.) ein Leerzeichen ein.",
    .sent_ws_desc = "Fehlendes Leerzeichen zwischen Sätzen oder nach Ordnungszahlen",
};

static const generic_msgs MSGS_CA = {
    .comma_desc = "Espais abans de coma i abans i després dels parèntesis",
    .comma_space_before = "Deixeu un espai després de la coma però no abans.",
    .comma_missing_space = "Deixeu un espai després de la coma.",
    .comma_after_open = "No poseu cap espai després dels parèntesis d'obertura.",
    .comma_before_close = "No poseu cap espai abans dels parèntesis de tancament.",
    .comma_before_dot = "No deixeu cap espai abans del punt.",
    .comma_quotes = "No poseu un espai a banda i banda d'un caràcter de cometes.",
    .punct_para_desc = "Falta un signe de puntuació al final del paràgraf",
    .punct_para_msg = "Afegiu un signe de puntuació al final del paràgraf.",
    .punct_cat = "Puntuació",
    .dp_desc = "Dos punts o dues comes consecutives",
    .dp_dot = "Dos punts consecutius.",
    .dp_dot_short = "Dos punts consecutius",
    .dp_comma = "Dues comes consecutives",
    .dp_comma_short = "Dues comes consecutives",
    .typography_cat = "Tipografia",
    .ws_msg = "Possible error: heu repetit un espai en blanc",
    .ws_desc = "Repetició d'espais en blanc (formatació incorrecta)",
    .casing_cat = "Majúscules i minúscules",
    .upper_msg = "Aquesta frase no comença amb majúscula.",
    .upper_short = "Majúscules i minúscules",
    .upper_desc = "Comproveu que la frase comença amb majúscula",
};

static const generic_msgs *msgs_for_code(const char *code) {
    if (!code) return NULL;
    if (strcmp(code, "es") == 0) return &MSGS_ES;
    if (strcmp(code, "gl") == 0) return &MSGS_GL;
    if (strcmp(code, "it") == 0) return &MSGS_IT;
    if (strcmp(code, "da") == 0) return &MSGS_DA;
    if (strcmp(code, "sk") == 0) return &MSGS_SK;
    if (strcmp(code, "ro") == 0) return &MSGS_RO;
    if (strcmp(code, "fr") == 0) return &MSGS_FR;
    if (strcmp(code, "ast") == 0) return &MSGS_AST;
    if (strcmp(code, "br") == 0) return &MSGS_BR;
    if (ll_is_german_code(code)) return &MSGS_DE;
    if (ll_is_catalan_code(code)) return &MSGS_CA;
    if (strcmp(code, "pt-BR") == 0) return &MSGS_PT_BR;
    if (ll_is_portuguese_code(code)) return &MSGS_PT_PT;
    if (strncmp(code, "en", 2) == 0 && (code[2] == '\0' || code[2] == '-')) return &MSGS_EN;
    return NULL;
}

int ll_language_add_native_rule(ll_language *lang, const ll_native_rule *nr) {
    if (!lang || !nr) return -1;
    ll_native_rule *nn = (ll_native_rule *)realloc(
        lang->native_rules, (lang->n_native_rules + 1) * sizeof(ll_native_rule));
    if (!nn) return -1;
    lang->native_rules = nn;
    lang->native_rules[lang->n_native_rules++] = *nr;
    return 0;
}

static const generic_msgs *rule_msgs(ll_language *lang, ll_rule *rule) {
    if (!lang || !rule) return NULL;
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        if (&lang->native_rules[i].rule == rule)
            return (const generic_msgs *)lang->native_rules[i].data;
    }
    return NULL;
}

int ll_native_push_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                         const char *message, const char *short_msg,
                         const char *const *suggestions, size_t n_suggestions) {
    if (out->n == out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(out->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        out->items = ni;
        out->cap = nc;
    }
    ll_rule_match *m = &out->items[out->n];
    memset(m, 0, sizeof(*m));
    m->rule = rule;
    m->from = from;
    m->to = to;
    m->message = strdup(message ? message : "");
    m->short_message = strdup(short_msg ? short_msg : "");
    if (n_suggestions > 0) {
        m->suggestions = (char **)calloc(n_suggestions, sizeof(char *));
        if (m->suggestions) {
            size_t made = 0;
            for (; made < n_suggestions; made++) {
                m->suggestions[made] = strdup(suggestions[made]);
                if (!m->suggestions[made]) break;
            }
            m->n_suggestions = made;
        }
    }
    if (!m->message || !m->short_message || (n_suggestions > 0 && !m->suggestions)) {
        free(m->message);
        free(m->short_message);
        if (m->suggestions) {
            for (size_t i = 0; i < m->n_suggestions; i++) free(m->suggestions[i]);
            free(m->suggestions);
        }
        memset(m, 0, sizeof(*m));
        return -1;
    }
    out->n++;
    return 0;
}

void ll_native_truncate(ll_rule_match_vec *v, size_t n) {
    for (size_t i = n; i < v->n; i++) ll_rule_match_free_one(&v->items[i]);
    if (v->n > n) v->n = n;
}

int ll_native_move_match(ll_rule_match_vec *out, ll_rule_match *m) {
    if (out->n == out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 4;
        ll_rule_match *ni = (ll_rule_match *)realloc(out->items, nc * sizeof(ll_rule_match));
        if (!ni) return -1;
        out->items = ni;
        out->cap = nc;
    }
    out->items[out->n++] = *m;
    memset(m, 0, sizeof(*m));
    return 0;
}

static int str_eq(const char *a, const char *b) {
    return a && b && strcmp(a, b) == 0;
}

/* ------------------------------------------------------------------ */
/* DOUBLE_PUNCTUATION (DoublePunctuationRule)                         */
/* ------------------------------------------------------------------ */

static int double_punct_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                              const char *text, ll_rule_match_vec *out) {
    (void)text;
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !tokens) return 0;
    size_t dot_count = 0, comma_count = 0, last_pos = 0;
    for (size_t i = 1; i < n_tokens; i++) {
        const char *tok = tokens[i].text ? tokens[i].text : "";
        const char *next = (i + 1 < n_tokens) ? tokens[i + 1].text : NULL;
        const char *prev2 = (i > 1) ? tokens[i - 2].text : NULL;
        if (strcmp(tok, ".") == 0) {
            dot_count++;
            comma_count = 0;
            last_pos = tokens[i].start;
        } else if (strcmp(tok, ",") == 0) {
            comma_count++;
            dot_count = 0;
            last_pos = tokens[i].start;
        }
        if (dot_count == 2 && !str_eq(next, ".") && !str_eq(next, "…") &&
            !str_eq(tok, "/") && !str_eq(next, "/") &&
            !str_eq(tok, "\\") && !str_eq(next, "\\") &&
            !str_eq(prev2, "?") && !str_eq(prev2, "!") &&
            !str_eq(prev2, "…") && !str_eq(prev2, ".")) {
            size_t from = last_pos > 0 ? last_pos - 1 : 0;
            size_t to = last_pos + 1;
            const char *sug[2] = {".", "…"};
            if (ll_native_push_match(out, rule, from, to, m->dp_dot, m->dp_dot_short, sug, 2) != 0) return -1;
            dot_count = 0;
        } else if (comma_count == 2 && !str_eq(next, ",")) {
            size_t from = last_pos > 0 ? last_pos - 1 : 0;
            size_t to = last_pos + 1;
            const char *sug[1] = {","};
            if (ll_native_push_match(out, rule, from, to, m->dp_comma, m->dp_comma_short, sug, 1) != 0)
                return -1;
            comma_count = 0;
        }
        if (!str_eq(tok, ".") && !str_eq(tok, ",")) {
            dot_count = 0;
            comma_count = 0;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* WHITESPACE_RULE (MultipleWhitespaceRule)                           */
/* ------------------------------------------------------------------ */

static int is_nonbreaking_ws(uint32_t cp) {
    return cp == 0x00A0 || cp == 0x2007 || cp == 0x202F || cp == 0x2060;
}

static int is_ws_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v' ||
           cp == 0x85 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000 || is_nonbreaking_ws(cp);
}

/* MultipleWhitespaceRule (WHITESPACE_RULE). LanguageTool walks each
 * analyzed sentence's token stream (including one token per whitespace
 * codepoint) rather than scanning the raw text, and its loop advances one
 * extra token after a linebreak. Mirror that token-level behavior here. */

typedef struct {
    const char *s;
    size_t len;
    size_t start, end;
    int ws;
    int linebreak;
} mw_tok;

typedef struct {
    mw_tok *items;
    size_t n, cap;
} mw_tok_vec;

static int mw_is_java_whitespace_cp(uint32_t cp) {
    if (cp >= 0x09 && cp <= 0x0D) return 1;
    if (cp >= 0x1C && cp <= 0x1F) return 1;
    if (cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A && cp != 0x2007) ||
        cp == 0x2028 || cp == 0x2029 || cp == 0x205F || cp == 0x3000)
        return 1;
    return 0;
}

/* StringTools.isWhitespace(token). */
static int mw_string_is_whitespace(const char *s, size_t len) {
    if (len == 1 && (s[0] == '\x01' || s[0] == '\x02')) return 0;
    if (len == 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB &&
        (unsigned char)s[2] == 0xBF)
        return 1;
    size_t pos = 0;
    int trimmed_len = 0;
    uint32_t only_cp = 0;
    while (pos < len) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + pos, &cp);
        if (k == 0) {
            cp = (unsigned char)s[pos];
            k = 1;
        }
        pos += k;
        if (cp <= 0x20) continue; /* Java String.trim */
        trimmed_len++;
        only_cp = cp;
        if (trimmed_len > 1) return 0;
    }
    if (trimmed_len == 0) return 1;
    if (only_cp == 0x200B || only_cp == 0x00A0 || only_cp == 0x202F) return 1;
    return mw_is_java_whitespace_cp(only_cp);
}

static int mw_string_is_linebreak(const char *s, size_t len) {
    if (len == 1) return s[0] == '\n' || s[0] == '\r';
    if (len == 2)
        return (s[0] == '\r' && s[1] == '\n') || (s[0] == '\n' && s[1] == '\r');
    return 0;
}

static int mw_contains_invisible(const char *s, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + pos, &cp);
        if (k == 0) {
            pos++;
            continue;
        }
        if (cp == 0x200B || cp == 0xFEFF || cp == 0x2060) return 1;
        pos += k;
    }
    return 0;
}

static int mw_is_nbsp(const mw_tok *t) {
    return t->len == 2 && (unsigned char)t->s[0] == 0xC2 && (unsigned char)t->s[1] == 0xA0;
}

static int mw_is_first_white(const mw_tok *t) {
    if (!(t->ws || mw_is_nbsp(t))) return 0;
    if (t->linebreak) return 0;
    return !mw_contains_invisible(t->s, t->len);
}

static int mw_is_removable_white(const mw_tok *t) {
    if (!(t->ws || mw_is_nbsp(t))) return 0;
    if (t->linebreak) return 0;
    if (t->len == 1 && t->s[0] == '\t') return 0;
    return !mw_contains_invisible(t->s, t->len);
}

static int mw_push(mw_tok_vec *v, const char *s, size_t len, size_t start, size_t end) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 64;
        mw_tok *ni = (mw_tok *)realloc(v->items, nc * sizeof(mw_tok));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    mw_tok *t = &v->items[v->n++];
    t->s = s;
    t->len = len;
    t->start = start;
    t->end = end;
    t->ws = mw_string_is_whitespace(s, len);
    t->linebreak = mw_string_is_linebreak(s, len);
    return 0;
}

static int mw_build_tokens(const ll_sentence *s, const char *text, mw_tok_vec *out) {
    memset(out, 0, sizeof(*out));
    /* SENT_START token at index 0 (empty text, isWhitespace() == true). */
    if (mw_push(out, "", 0, s->start, s->start) != 0) return -1;
    size_t ti = 0;
    if (s->n_tokens > 0 && s->tokens[0].sent_start) ti = 1;
    size_t pos = s->start;
    for (; ti < s->n_tokens; ti++) {
        const ll_token *tok = &s->tokens[ti];
        if (tok->start > pos) {
            size_t gap_end = tok->start < s->end ? tok->start : s->end;
            while (pos < gap_end) {
                uint32_t cp = 0;
                size_t k = ll_utf8_decode(text + pos, &cp);
                if (k == 0 || pos + k > gap_end) break;
                if (mw_push(out, text + pos, k, pos, pos + k) != 0) return -1;
                pos += k;
            }
        }
        if (tok->start >= pos) {
            const char *ts = tok->text ? tok->text : "";
            if (mw_push(out, ts, strlen(ts), tok->start, tok->end) != 0) return -1;
        }
        if (tok->end > pos) pos = tok->end;
    }
    while (pos < s->end) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + pos, &cp);
        if (k == 0 || pos + k > s->end) break;
        if (mw_push(out, text + pos, k, pos, pos + k) != 0) return -1;
        pos += k;
    }
    return 0;
}

static int whitespace_rule_match(ll_language *lang, ll_rule *rule, const char *text,
                                 ll_sentence *sentences, size_t n_sentences,
                                 ll_rule_match_vec *out) {
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !text || !sentences) return 0;
    for (size_t si = 0; si < n_sentences; si++) {
        mw_tok_vec toks;
        if (mw_build_tokens(&sentences[si], text, &toks) != 0) {
            free(toks.items);
            return -1;
        }
        size_t i = 1;
        int rc = 0;
        while (i < toks.n) {
            mw_tok *tok = &toks.items[i];
            if (mw_is_first_white(tok)) {
                size_t nfirst = i;
                i++;
                while (i < toks.n && mw_is_removable_white(&toks.items[i])) i++;
                if (i > nfirst + 1) {
                    size_t last = i - 1;
                    size_t from = toks.items[nfirst].start;
                    size_t to = toks.items[last].end;
                    char *sug = (char *)malloc(toks.items[nfirst].len + 1);
                    if (!sug) {
                        rc = -1;
                        break;
                    }
                    memcpy(sug, toks.items[nfirst].s, toks.items[nfirst].len);
                    sug[toks.items[nfirst].len] = '\0';
                    const char *sugs[1] = {sug};
                    rc = ll_native_push_match(out, rule, from, to, m->ws_msg, "", sugs, 1);
                    free(sug);
                    if (rc != 0) break;
                }
                /* Outer for increment lands on the first non-removable token. */
            } else if (tok->linebreak) {
                i++;
                while (i < toks.n && mw_is_removable_white(&toks.items[i])) i++;
                /* Java's outer for loop consumes the first non-removable token. */
                if (i < toks.n) i++;
            } else {
                i++;
            }
        }
        free(toks.items);
        if (rc != 0) return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* UPPERCASE_SENTENCE_START (UppercaseSentenceStartRule)              */
/* ------------------------------------------------------------------ */

static int contains_ascii_digit(const char *s) {
    if (!s) return 0;
    for (; *s; s++)
        if (*s >= '0' && *s <= '9') return 1;
    return 0;
}

static int is_sentence_end_token(const char *s) {
    return str_eq(s, ".") || str_eq(s, "?") || str_eq(s, "!") || str_eq(s, "…");
}

static int matches_sentence_end1(const char *s) {
    if (!s) return 0;
    if (s[0] == '\0') return 1;
    if (s[1] == '\0' && (s[0] == '.' || s[0] == '?' || s[0] == '!' ||
                         (unsigned char)s[0] == 0xE2)) {
        /* UTF-8 "…" is 3 bytes; handled below by codepoint compare */
    }
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    return k == strlen(s) && (cp == '.' || cp == '?' || cp == '!' || cp == 0x2026);
}

static int is_ws_or_quote_token(const char *s) {
    if (!s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || k != strlen(s)) return 0;
    switch (cp) {
        case ' ': case '"': case '\'': case '\n':
        case 0x201E: case 0x00AB: case 0x00BB: case 0x2018: case 0x2019:
        case 0x201C: case 0x201D:
            return 1;
        default:
            return 0;
    }
}

static int is_quote_start_token(const char *s) {
    if (!s) return 0;
    return str_eq(s, "\"") || str_eq(s, "'") || str_eq(s, "„") || str_eq(s, "»") ||
           str_eq(s, "«") || str_eq(s, "“") || str_eq(s, "‘") || str_eq(s, "¡") ||
           str_eq(s, "¿");
}

static int only_lowercase_start(const char *s) {
    if (!s || strlen(s) < 2) return 0;
    unsigned char c0 = (unsigned char)s[0], c1 = (unsigned char)s[1];
    return c0 >= 'a' && c0 <= 'z' && c1 >= 'A' && c1 <= 'Z';
}

static int is_camel_case_word(const char *s) {
    if (!s || !*s) return 0;
    size_t i = 0;
    while (s[i] >= 'a' && s[i] <= 'z') i++;
    if (i == 0) return 0;
    if (!(s[i] >= 'A' && s[i] <= 'Z')) return 0;
    i++;
    if (!s[i]) return 0;
    for (; s[i]; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
    }
    return 1;
}

static int is_upper_exception(const char *s) {
    return str_eq(s, "n") || str_eq(s, "w") || str_eq(s, "x86") || str_eq(s, "ⓒ") ||
           str_eq(s, "ø") || str_eq(s, "cc") || str_eq(s, "pH") || str_eq(s, "heylogin");
}

static int is_roman_numeral_en(const char *s) {
    if (!s || !*s) return 0;
    /* [a-z]|(m{0,4}(c[md]|d?c{0,3})(x[cl]|l?x{0,3})(i[xv]|v?i{0,3}))$ */
    if (s[0] && !s[1] && s[0] >= 'a' && s[0] <= 'z') return 1;
    for (const char *p = s; *p; p++)
        if (!(*p == 'm' || *p == 'c' || *p == 'd' || *p == 'x' || *p == 'l' || *p == 'i' || *p == 'v'))
            return 0;
    size_t len = strlen(s);
    /* Try all valid decompositions; strings are short. */
    for (size_t m = 0; m <= 4 && m <= len; m++) {
        for (size_t i = 0; i < m; i++) if (s[i] != 'm') goto next_m;
        {
            size_t p = m;
            size_t cstart = p;
            int ok_c = 0;
            /* (c[md]|d?c{0,3}) */
            for (size_t ccount = 0; ccount <= 3; ccount++) {
                /* optional d before c's: d? c{0,3} */
                size_t q = p;
                if (q < len && s[q] == 'd') q++;
                size_t r = q;
                size_t cc = 0;
                while (r < len && s[r] == 'c' && cc < ccount) { r++; cc++; }
                if (cc == ccount) {
                    (void)r;
                }
            }
            /* simpler: enumerate d? and c{0,3} then x[cl]|l?x{0,3}, then i[xv]|v?i{0,3} */
            (void)cstart; (void)ok_c;
            for (int has_cmd = 0; has_cmd < 2; has_cmd++) {
                size_t q = p;
                if (has_cmd) {
                    if (q + 1 < len && s[q] == 'c' && (s[q + 1] == 'm' || s[q + 1] == 'd')) q += 2;
                    else continue;
                } else {
                    if (q < len && s[q] == 'd') q++;
                    int ok = 1;
                    for (size_t c = 0; c < 3 && q < len && s[q] == 'c'; c++) q++;
                    if (!ok) continue;
                }
                size_t xstart = q;
                for (int has_xcl = 0; has_xcl < 2; has_xcl++) {
                    size_t q2 = xstart;
                    if (has_xcl) {
                        if (q2 + 1 < len && s[q2] == 'x' && (s[q2 + 1] == 'c' || s[q2 + 1] == 'l')) q2 += 2;
                        else continue;
                    } else {
                        if (q2 < len && s[q2] == 'l') q2++;
                        for (size_t x = 0; x < 3 && q2 < len && s[q2] == 'x'; x++) q2++;
                    }
                    size_t istart = q2;
                    for (int has_ixv = 0; has_ixv < 2; has_ixv++) {
                        size_t q3 = istart;
                        if (has_ixv) {
                            if (q3 + 1 < len && s[q3] == 'i' && (s[q3 + 1] == 'x' || s[q3 + 1] == 'v')) q3 += 2;
                            else continue;
                        } else {
                            if (q3 < len && s[q3] == 'v') q3++;
                            for (size_t ii = 0; ii < 3 && q3 < len && s[q3] == 'i'; ii++) q3++;
                        }
                        if (q3 == len) return 1;
                    }
                }
            }
        }
    next_m:;
    }
    return 0;
}

static int is_url_like(const char *s) {
    if (!s) return 0;
    if (strstr(s, "://")) return 1;
    if (strncmp(s, "www.", 4) == 0) return 1;
    return 0;
}

static int is_email_like(const char *s) {
    if (!s) return 0;
    const char *at = strchr(s, '@');
    if (!at || at == s || !at[1]) return 0;
    return strchr(at + 1, '.') != NULL;
}

static int token_has_pos(const ll_token *tok, const char *pos) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, pos) == 0) return 1;
    }
    return 0;
}

static int sentence_text_nonempty(const char *text, size_t start, size_t end) {
    if (!text || end <= start) return 0;
    for (size_t i = start; i < end;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + i, &cp);
        if (k == 0) break;
        if (cp == 0x00A0) cp = ' ';
        if (!is_ws_cp(cp)) return 1;
        i += k;
    }
    return 0;
}

static int sentence_has_digit_dot(const char *text, size_t start, size_t end) {
    if (!text || end <= start) return 0;
    size_t len = end - start;
    /* \d+\. .* (whole sentence starts with digits, dot, space) */
    size_t i = start;
    size_t nd = 0;
    while (i < end && text[i] >= '0' && text[i] <= '9') { i++; nd++; }
    if (nd > 0 && i + 1 < end && text[i] == '.' && text[i + 1] == ' ' && len > i + 1 - start)
        return 1;
    /* .*\n\d+\. (last line is digits followed by a dot at end) */
    for (size_t j = end; j > start; j--) {
        if (text[j - 1] == '\n') {
            size_t k = j;
            size_t nd2 = 0;
            while (k < end && text[k] >= '0' && text[k] <= '9') { k++; nd2++; }
            if (nd2 > 0 && k + 1 == end && text[k] == '.') return 1;
            break;
        }
    }
    return 0;
}

static int uppercase_sentence_start_match(ll_language *lang, ll_rule *rule, const char *text,
                                          ll_sentence *sentences, size_t n_sentences,
                                          ll_rule_match_vec *out) {
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !sentences) return 0;
    if (n_sentences == 1 && sentences[0].n_tokens == 2) return 0;
    int portuguese = ll_is_portuguese_code(lang->code); /* dashes introduce dialogue */
    const char *prev_token = "";
    int digit_dot = 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t n = s->n_tokens;
        if (n < 2) return 0;
        size_t idx = 1;
        ll_token *tok = &tokens[1];
        const char *tok_text = tok->text ? tok->text : "";
        const char *quoted = NULL;
        if (n >= 3 && (is_quote_start_token(tok_text) ||
                       (portuguese && (str_eq(tok_text, "-") || str_eq(tok_text, "–") ||
                                       str_eq(tok_text, "—"))))) {
            idx = 2;
            quoted = tokens[2].text ? tokens[2].text : "";
        }
        const char *word = quoted ? quoted : tok_text;
        const char *last_tok = tokens[n - 1].text ? tokens[n - 1].text : "";
        if (is_ws_or_quote_token(last_tok) && n >= 2)
            last_tok = tokens[n - 2].text ? tokens[n - 2].text : "";
        int skip = 0;
        if (str_eq(prev_token, ",") || str_eq(prev_token, ";")) skip = 1;
        if (contains_ascii_digit(tokens[idx].text ? tokens[idx].text : "")) skip = 1;
        if (!matches_sentence_end1(prev_token) && !is_sentence_end_token(last_tok)) skip = 1;
        if (sentence_text_nonempty(text, s->start, s->end)) prev_token = last_tok;
        if (idx + 1 < n && is_roman_numeral_en(tokens[idx].text ? tokens[idx].text : "")) {
            const char *nx = tokens[idx + 1].text ? tokens[idx + 1].text : "";
            if (str_eq(nx, ".") || str_eq(nx, ")")) skip = 1;
        }
        if (digit_dot || is_url_like(word) || is_email_like(word) ||
            tok->immunized || token_has_pos(&tokens[idx], "_IS_URL"))
            skip = 1;
        if (word && *word) {
            uint32_t first_cp = 0;
            size_t k = ll_utf8_decode(word, &first_cp);
            if (k > 0 && ll_utf8_is_lower(first_cp)) {
                char *upper = ll_utf8_upper_first(word);
                if (upper && strcmp(upper, word) != 0 && !skip &&
                    !only_lowercase_start(word) && !is_upper_exception(word) &&
                    !is_camel_case_word(word)) {
                    const char *sug[1] = {upper};
                    if (ll_native_push_match(out, rule, tokens[idx].start, tokens[idx].end, m->upper_msg,
                                   m->upper_short, sug, 1) != 0) {
                        free(upper);
                        return -1;
                    }
                }
                free(upper);
            }
        }
        digit_dot = sentence_has_digit_dot(text, s->start, s->end);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* SENTENCE_WHITESPACE (SentenceWhitespaceRule)                       */
/* ------------------------------------------------------------------ */

static int sentence_ends_with_whitespace(const char *text, const ll_sentence *s) {
    if (!text || s->n_tokens < 1) return 0;
    const ll_token *last = &s->tokens[s->n_tokens - 1];
    if (s->end <= last->end) return 0;
    /* Last codepoint in the trailing gap must be whitespace. */
    size_t p = last->end;
    size_t last_start = p;
    uint32_t last_cp = 0;
    while (p < s->end) {
        last_start = p;
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0) break;
        last_cp = cp;
        p += k;
    }
    (void)last_start;
    return is_ws_cp(last_cp) || is_nonbreaking_ws(last_cp);
}

/* "Am 1.": a number right before the last token. */
static int sentence_ends_with_number(const ll_sentence *s) {
    size_t n = s->n_tokens;
    if (n < 3 || s->tokens[n - 2].end != s->tokens[n - 1].start) return 0;
    const char *p = s->tokens[n - 2].text;
    if (!p || !*p) return 0;
    while (*p) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0 || !ll_utf8_is_digit(cp)) return 0;
        p += k;
    }
    return 1;
}

static int sentence_whitespace_match(ll_language *lang, ll_rule *rule, const char *text,
                                     ll_sentence *sentences, size_t n_sentences,
                                     ll_rule_match_vec *out) {
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !m->sent_ws_msg || !sentences) return 0;
    int first = 1;
    int no_space = 0;
    int after_number = 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        if (first) {
            first = 0;
        } else if (!no_space && s->n_tokens > 1) {
            const ll_token *tok = &s->tokens[1];
            const char *ttext = tok->text ? tok->text : "";
            size_t sl = strlen(ttext) + 2;
            char *sug = (char *)malloc(sl);
            if (sug) {
                snprintf(sug, sl, " %s", ttext);
                const char *sugs[1] = {sug};
                const char *msg = after_number ? m->sent_ws_number_msg : m->sent_ws_msg;
                int rc = ll_native_push_match(out, rule, tok->start, tok->end, msg, "", sugs, 1);
                free(sug);
                if (rc != 0) return -1;
            }
        }
        no_space = sentence_ends_with_whitespace(text, s);
        after_number = m->sent_ws_number_msg && sentence_ends_with_number(s);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* COMMA_PARENTHESIS_WHITESPACE (CommaWhitespaceRule)                 */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *s;
    size_t len;
    size_t start, end;
    int ws;
    int immunized;
} ctok;

typedef struct {
    ctok *items;
    size_t n, cap;
} ctok_vec;

static int ctok_push(ctok_vec *v, const char *s, size_t len, size_t start, size_t end, int ws) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 32;
        ctok *ni = (ctok *)realloc(v->items, nc * sizeof(ctok));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    ctok *t = &v->items[v->n++];
    t->s = s;
    t->len = len;
    t->start = start;
    t->end = end;
    t->ws = ws;
    t->immunized = 0;
    return 0;
}

static int ctok_eq(const ctok *t, const char *lit) {
    size_t ll = strlen(lit);
    return t && t->len == ll && memcmp(t->s, lit, ll) == 0;
}

static int ctok_first_cp(const ctok *t, uint32_t *cp) {
    if (!t || t->len == 0) return 0;
    char buf[8];
    size_t n = t->len < sizeof(buf) - 1 ? t->len : sizeof(buf) - 1;
    memcpy(buf, t->s, n);
    buf[n] = '\0';
    return ll_utf8_decode(buf, cp) > 0;
}

static int ctok_is_quote(const ctok *t) {
    if (!t) return 0;
    uint32_t cp = 0;
    if (!ctok_first_cp(t, &cp)) return 0;
    size_t k = ll_utf8_decode(t->s, &cp);
    if (k != t->len) return 0;
    return cp == '\'' || cp == '"' || cp == 0x2019 || cp == 0x201D || cp == 0x201C ||
           cp == 0x00AB || cp == 0x00BB;
}

static int ctok_is_hyphen_or_comma(const ctok *t) {
    return ctok_eq(t, "-") || ctok_eq(t, ",");
}

static int ctok_contains_digit(const ctok *t) {
    if (!t) return 0;
    for (size_t i = 0; i < t->len;) {
        char buf[8];
        size_t n = t->len - i < sizeof(buf) - 1 ? t->len - i : sizeof(buf) - 1;
        memcpy(buf, t->s + i, n);
        buf[n] = '\0';
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(buf, &cp);
        if (k == 0) break;
        if (ll_utf8_is_digit(cp)) return 1;
        i += k;
    }
    return 0;
}

static int ctok_is_digit_or_dot(const ctok *t) {
    uint32_t cp = 0;
    if (!ctok_first_cp(t, &cp)) return 0;
    return cp == '.' || ll_utf8_is_digit(cp);
}

static int ctok_is_left_bracket(const ctok *t) {
    uint32_t cp = 0;
    return ctok_first_cp(t, &cp) && cp == '(';
}

static int ctok_is_right_bracket(const ctok *t) {
    uint32_t cp = 0;
    return ctok_first_cp(t, &cp) && cp == ')';
}

static int ctok_is_whitespace_token(const ctok *t) {
    if (!t) return 0;
    if (t->ws) return 1;
    if (t->len == 0) return 1;
    uint32_t cp = 0;
    if (!ctok_first_cp(t, &cp)) return 0;
    size_t k = ll_utf8_decode(t->s, &cp);
    if (k != t->len) return 0;
    if (cp == 0x200B) return 0;
    return is_ws_cp(cp) || is_nonbreaking_ws(cp);
}

static int ctok_eq_ci(const ctok *t, const char *lit) {
    size_t ll = strlen(lit);
    if (!t || t->len != ll) return 0;
    for (size_t i = 0; i < ll; i++) {
        unsigned char a = (unsigned char)t->s[i];
        unsigned char b = (unsigned char)lit[i];
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int ctok_is_domain(const ctok *t) {
    if (!t) return 0;
    if (ctok_eq_ci(t, "com") || ctok_eq_ci(t, "org") || ctok_eq_ci(t, "net") ||
        ctok_eq_ci(t, "int") || ctok_eq_ci(t, "edu") || ctok_eq_ci(t, "gov") ||
        ctok_eq_ci(t, "mil"))
        return 1;
    if (t->len == 2) {
        char c0 = t->s[0], c1 = t->s[1];
        if (c0 >= 'A' && c0 <= 'Z') c0 = (char)(c0 - 'A' + 'a');
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
        return c0 >= 'a' && c0 <= 'z' && c1 >= 'a' && c1 <= 'z';
    }
    return 0;
}

static int ctok_is_file_extension(const ctok *t) {
    if (!t) return 0;
    size_t len = t->len;
    const char *s = t->s;
    size_t main_len = len;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '-') {
            if (i + 1 >= len) return 0;
            main_len = i;
            break;
        }
    }
    if (main_len == 2) return s[0] == 'a' && s[1] == 'i';
    if (main_len == 3 && ((s[0] == 'm' && s[1] == 'p' && (s[2] == '3' || s[2] == '4')) ||
                          (s[0] == 'M' && s[1] == 'P' && (s[2] == '3' || s[2] == '4'))))
        return 1;
    if (main_len < 3 || main_len > 4) return 0;
    int lower = 1, upper = 1;
    for (size_t i = 0; i < main_len; i++) {
        if (!(s[i] >= 'a' && s[i] <= 'z')) lower = 0;
        if (!(s[i] >= 'A' && s[i] <= 'Z')) upper = 0;
    }
    return lower || upper;
}

static int build_sentence_ctoks(const ll_sentence *s, const char *text, ctok_vec *out) {
    memset(out, 0, sizeof(*out));
    if (ctok_push(out, "", 0, s->start, s->start, 1) != 0) return -1;
    size_t pos = s->start;
    for (size_t ti = 0; ti < s->n_tokens; ti++) {
        const ll_token *tok = &s->tokens[ti];
        if (ti == 0) {
            /* SENT_START pseudo-token already pushed */
            pos = tok->end > pos ? tok->end : pos;
            continue;
        }
        while (pos < tok->start) {
            uint32_t cp = 0;
            size_t k = ll_utf8_decode(text + pos, &cp);
            if (k == 0) break;
            if (pos + k > tok->start) break;
            int ws = (is_ws_cp(cp) || is_nonbreaking_ws(cp)) && cp != 0x200B;
            if (ctok_push(out, text + pos, k, pos, pos + k, ws) != 0) return -1;
            pos += k;
        }
        const char *ts = tok->text ? tok->text : "";
        size_t tl = strlen(ts);
        if (ctok_push(out, ts, tl, tok->start, tok->end, 0) != 0) return -1;
        out->items[out->n - 1].immunized = tok->immunized;
        pos = tok->end > pos ? tok->end : pos;
    }
    while (pos < s->end) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + pos, &cp);
        if (k == 0) break;
        if (pos + k > s->end) break;
        int ws = (is_ws_cp(cp) || is_nonbreaking_ws(cp)) && cp != 0x200B;
        if (ctok_push(out, text + pos, k, pos, pos + k, ws) != 0) return -1;
        pos += k;
    }
    return 0;
}

/* GermanCommaWhitespaceRule: [a-z]{2,10}-Domains? */
static int ctok_is_german_domain_word(const ctok *t) {
    size_t n = 0;
    while (n < t->len && t->s[n] >= 'a' && t->s[n] <= 'z') n++;
    if (n < 2 || n > 10) return 0;
    size_t rest = t->len - n;
    return (rest == 7 && memcmp(t->s + n, "-Domain", 7) == 0) ||
           (rest == 8 && memcmp(t->s + n, "-Domains", 8) == 0);
}

static int comma_whitespace_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                       ll_sentence *sentences, size_t n_sentences,
                                       ll_rule_match_vec *out) {
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !sentences) return 0;
    for (size_t si = 0; si < n_sentences; si++) {
        const ll_sentence *s = &sentences[si];
        ctok_vec toks;
        if (build_sentence_ctoks(s, text, &toks) != 0) {
            free(toks.items);
            return -1;
        }
        const ctok *prev = NULL;
        const ctok *prev_prev = NULL;
        int prev_white = 0;
        for (size_t i = 0; i < toks.n; i++) {
            const ctok *tok = &toks.items[i];
            int is_ws = ctok_is_whitespace_token(tok);
            const char *msg = NULL;
            char *suggestion = NULL;
            int two = 0;
            int prev_is_quote = ctok_is_quote(prev);
            int tok_is_quote = ctok_is_quote(tok);
            if (is_ws) {
                if (prev && ctok_is_left_bracket(prev)) {
                    msg = m->comma_after_open;
                    suggestion = strndup(prev->s, prev->len);
                } else if (prev_is_quote && prev_prev && prev_prev->len == 1 &&
                           prev_prev->s[0] == ' ' && !m->comma_quotes_off) {
                    msg = m->comma_quotes;
                    suggestion = strndup(prev->s, prev->len);
                    two = 1;
                }
            } else if (prev && ctok_eq(prev, ",") && !tok_is_quote &&
                       !ctok_is_hyphen_or_comma(tok) && !ctok_contains_digit(prev_prev) &&
                       !ctok_contains_digit(tok) && !(prev_prev && ctok_eq(prev_prev, ","))) {
                msg = m->comma_missing_space;
                size_t sl = tok->len + 3;
                suggestion = (char *)malloc(sl);
                if (suggestion) {
                    suggestion[0] = ',';
                    suggestion[1] = ' ';
                    memcpy(suggestion + 2, tok->s, tok->len);
                    suggestion[2 + tok->len] = '\0';
                }
            }
            if (prev_white && !msg) {
                if (ctok_is_right_bracket(tok)) {
                    msg = m->comma_before_close;
                    suggestion = strndup(tok->s, tok->len);
                } else if (ctok_eq(tok, ",")) {
                    msg = m->comma_space_before;
                    suggestion = strdup(",");
                    if (i + 1 < toks.n && ctok_eq(&toks.items[i + 1], ",")) {
                        msg = NULL;
                    } else if (i + 1 < toks.n && !ctok_is_whitespace_token(&toks.items[i + 1])) {
                        free(suggestion);
                        suggestion = strdup(", ");
                    }
                } else if (ctok_eq(tok, ".")) {
                    const ctok *next = (i + 1 < toks.n) ? &toks.items[i + 1] : NULL;
                    if (!ctok_is_domain(next) && !ctok_is_file_extension(next)) {
                        msg = m->comma_before_dot;
                        suggestion = strdup(".");
                        if (next && ctok_is_digit_or_dot(next)) {
                            msg = NULL;
                        } else if (i + 2 < toks.n && ctok_eq(next, "/")) {
                            const ctok *n2 = &toks.items[i + 2];
                            int alpha = n2->len > 0;
                            for (size_t k = 0; k < n2->len; k++) {
                                char c = n2->s[k];
                                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
                                    alpha = 0;
                                    break;
                                }
                            }
                            if (alpha) msg = NULL;
                        }
                    }
                }
            }
            /* "- [ ]" syntax, e.g. on GitHub */
            if (msg && ((msg == m->comma_after_open && ctok_eq(prev, "[") && ctok_eq(tok, " ") &&
                         i + 1 < toks.n && ctok_eq(&toks.items[i + 1], "]")) ||
                        (msg == m->comma_before_close && ctok_eq(tok, "]") && ctok_eq(prev, " ") &&
                         ctok_eq(prev_prev, "["))))
                msg = NULL;
            if (msg && m == &MSGS_DE && ctok_eq(tok, ".") && i + 2 < toks.n &&
                ctok_is_german_domain_word(&toks.items[i + 1]))
                msg = NULL;
            if (msg && !tok->immunized) {
                size_t from = prev ? prev->start : tok->start;
                if (two && i >= 2) from = toks.items[i - 2].start;
                size_t to = tok->end;
                const char *mark = text + from;
                size_t mark_len = to > from ? to - from : 0;
                int noop = 0;
                if (to < s->end && !two && suggestion && strlen(suggestion) == mark_len &&
                    memcmp(mark, suggestion, mark_len) == 0)
                    noop = 1;
                if (!noop) {
                    if (two && suggestion) {
                        size_t sl = strlen(suggestion);
                        char *s1 = (char *)malloc(sl + 2);
                        char *s2 = (char *)malloc(sl + 2);
                        if (s1 && s2) {
                            memcpy(s1, suggestion, sl);
                            s1[sl] = ' ';
                            s1[sl + 1] = '\0';
                            s2[0] = ' ';
                            memcpy(s2 + 1, suggestion, sl);
                            s2[sl + 1] = '\0';
                            const char *sugs[2] = {s1, s2};
                            if (ll_native_push_match(out, rule, from, to, msg, "", sugs, 2) != 0) {
                                free(s1); free(s2); free(suggestion); free(toks.items);
                                return -1;
                            }
                        }
                        free(s1);
                        free(s2);
                    } else if (suggestion) {
                        const char *sugs[1] = {suggestion};
                        if (ll_native_push_match(out, rule, from, to, msg, "", sugs, 1) != 0) {
                            free(suggestion);
                            free(toks.items);
                            return -1;
                        }
                    }
                }
            }
            free(suggestion);
            prev_prev = prev;
            prev = tok;
            prev_white = is_ws && !(tok->ws && 0);
        }
        free(toks.items);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* PUNCTUATION_PARAGRAPH_END (PunctuationMarkAtParagraphEnd)          */
/* ------------------------------------------------------------------ */

static int tok_is_word(const ll_token *tok) {
    if (!tok || !tok->text || !*tok->text) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(tok->text, &cp);
    return k > 0 && ll_utf8_is_letter(cp);
}

static int tok_is_punct_mark(const ll_token *tok) {
    if (!tok || !tok->text) return 0;
    return str_eq(tok->text, ".") || str_eq(tok->text, "!") || str_eq(tok->text, "?") ||
           str_eq(tok->text, ":") || str_eq(tok->text, ",") || str_eq(tok->text, ";");
}

static int tok_is_quotation_mark(const ll_token *tok) {
    if (!tok || !tok->text) return 0;
    const char *t = tok->text;
    return str_eq(t, "„") || str_eq(t, "»") || str_eq(t, "«") || str_eq(t, "\"") ||
           str_eq(t, "”") || str_eq(t, "″") || str_eq(t, "’") || str_eq(t, "‚") ||
           str_eq(t, "‘") || str_eq(t, "›") || str_eq(t, "‹") || str_eq(t, "′") ||
           str_eq(t, "'");
}

static int slice_ends_with(const char *text, size_t start, size_t end, const char *suffix) {
    size_t sl = strlen(suffix);
    if (end < start || end - start < sl) return 0;
    return memcmp(text + end - sl, suffix, sl) == 0;
}

static int slice_starts_with(const char *text, size_t start, size_t end, const char *prefix) {
    size_t pl = strlen(prefix);
    if (end < start || end - start < pl) return 0;
    return memcmp(text + start, prefix, pl) == 0;
}

static int is_numeric_sentence(const char *text, const ll_sentence *s) {
    if (!text || s->end <= s->start) return 0;
    size_t i = s->start, end = s->end;
    while (i < end && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r'))
        i++;
    while (end > i && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' ||
                       text[end - 1] == '\r'))
        end--;
    if (i == end) return 0;
    for (size_t k = i; k < end; k++) {
        if (!((text[k] >= '0' && text[k] <= '9') || text[k] == '.')) return 0;
    }
    return 1;
}

static int is_paragraph_end(const char *text, ll_sentence *sentences, size_t n_sentences,
                            size_t idx) {
    if (idx >= n_sentences - 1) return 1;
    const ll_sentence *s = &sentences[idx];
    if (slice_ends_with(text, s->start, s->end, "\n\n") ||
        slice_ends_with(text, s->start, s->end, "\n\r\n\r") ||
        slice_ends_with(text, s->start, s->end, "\r\n\r\n"))
        return 1;
    const ll_sentence *next = &sentences[idx + 1];
    if (slice_starts_with(text, next->start, next->end, "\n") ||
        slice_starts_with(text, next->start, next->end, "\r\n"))
        return 1;
    return 0;
}

static int punctuation_paragraph_end_match(ll_language *lang, ll_rule *rule, const char *text,
                                           ll_sentence *sentences, size_t n_sentences,
                                           ll_rule_match_vec *out) {
    const generic_msgs *m = rule_msgs(lang, rule);
    if (!m || !m->punct_para_msg || !sentences) return 0;
    int last_para = -1;
    for (size_t n = 0; n < n_sentences; n++) {
        if (!is_paragraph_end(text, sentences, n_sentences, n)) continue;
        ll_sentence *s = &sentences[n];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        if (nt > 2) {
            int is_first_word = 0;
            if (tok_is_word(&tokens[1]) && !tok_is_punct_mark(&tokens[2])) is_first_word = 1;
            else if (nt > 3 && tok_is_quotation_mark(&tokens[1]) && tok_is_word(&tokens[2]) &&
                     !tok_is_punct_mark(&tokens[3]))
                is_first_word = 1;
            int ignore_sentence = 0;
            if (n == 1 && is_numeric_sentence(text, &sentences[0])) ignore_sentence = 1;
            if (n > 0 && is_numeric_sentence(text, &sentences[n - 1])) ignore_sentence = 1;
            if ((int)n - last_para > 1 && is_first_word && !ignore_sentence) {
                size_t last_nw = nt - 1;
                while (last_nw > 0 && tokens[last_nw].text &&
                       (str_eq(tokens[last_nw].text, "\n") || str_eq(tokens[last_nw].text, "\r\n")))
                    last_nw--;
                if (nt >= 2 && tokens[nt - 2].text && str_eq(tokens[nt - 2].text, ":") &&
                    tokens[nt - 1].text && is_url_like(tokens[nt - 1].text)) {
                    last_para = (int)n;
                    continue;
                }
                const char *last_text = tokens[last_nw].text ? tokens[last_nw].text : "";
                size_t last_len = strlen(last_text);
                int starts_http = last_len >= 4 &&
                                  (last_text[0] == 'h' || last_text[0] == 'H') &&
                                  (last_text[1] == 't' || last_text[1] == 'T') &&
                                  (last_text[2] == 't' || last_text[2] == 'T') &&
                                  (last_text[3] == 'p' || last_text[3] == 'P');
                int starts_ftp = last_len >= 3 &&
                                 (last_text[0] == 'f' || last_text[0] == 'F') &&
                                 (last_text[1] == 't' || last_text[1] == 'T') &&
                                 (last_text[2] == 'p' || last_text[2] == 'P');
                if ((last_len > 30 && starts_http) || starts_ftp) {
                    continue;
                }
                int ends_word = tok_is_word(&tokens[last_nw]);
                int ends_quote_word = last_nw > 0 && tok_is_quotation_mark(&tokens[last_nw]) &&
                                      tok_is_word(&tokens[last_nw - 1]);
                if (ends_word || ends_quote_word) {
                    const char *base = tokens[last_nw].text ? tokens[last_nw].text : "";
                    static const char *marks[6] = {".", "!", "?", ":", ",", ";"};
                    char *sugs[6] = {0};
                    const char *sug_ptrs[6] = {0};
                    size_t bl = strlen(base);
                    int ok = 1;
                    for (int k = 0; k < 6; k++) {
                        sugs[k] = (char *)malloc(bl + 2);
                        if (!sugs[k]) { ok = 0; break; }
                        memcpy(sugs[k], base, bl);
                        sugs[k][bl] = marks[k][0];
                        sugs[k][bl + 1] = '\0';
                        sug_ptrs[k] = sugs[k];
                    }
                    int rc = ok ? ll_native_push_match(out, rule, tokens[last_nw].start, tokens[last_nw].end,
                                             m->punct_para_msg, "", sug_ptrs, 6)
                                : -1;
                    for (int k = 0; k < 6; k++) free(sugs[k]);
                    if (rc != 0) return -1;
                }
            }
        }
        last_para = (int)n;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Registration                                                       */
/* ------------------------------------------------------------------ */

void *ll_native_rule_data(ll_language *lang, ll_rule *rule) {
    if (!lang || !rule) return NULL;
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        if (&lang->native_rules[i].rule == rule) return lang->native_rules[i].data;
    }
    return NULL;
}

/* StringTools.toId: uppercase, trim, spaces -> '_', apostrophes -> "_Q_",
 * characters outside [A-Z\u00c0-\u00d6\u00d8-\u00de] -> '_'. */
static char *to_id(const char *input) {
    if (!input) return strdup("");
    char *upper = ll_utf8_toupper(input);
    if (!upper) return NULL;
    size_t len = strlen(upper);
    size_t start = 0, end = len;
    while (start < end && (unsigned char)upper[start] <= ' ') start++;
    while (end > start && (unsigned char)upper[end - 1] <= ' ') end--;
    char *out = (char *)malloc((end - start) * 4 + 8);
    if (!out) {
        free(upper);
        return NULL;
    }
    size_t o = 0;
    for (size_t i = start; i < end;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(upper + i, &cp);
        if (k == 0) break;
        if (cp == ' ') {
            out[o++] = '_';
        } else if (cp == '\'') {
            memcpy(out + o, "_Q_", 3);
            o += 3;
        } else if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xD6) ||
                   (cp >= 0xD8 && cp <= 0xDE)) {
            o += ll_utf8_encode(cp, out + o);
        } else {
            out[o++] = '_';
        }
        i += k;
    }
    out[o] = '\0';
    free(upper);
    return out;
}

char *ll_native_to_id(const ll_language *lang, const char *input) {
    if (!input || !lang || !ll_is_german_code(lang->code)) return to_id(input);
    static const char *const umlauts[] = {"ä", "ae", "ö", "oe", "ü", "ue",
                                          "Ä", "AE", "Ö", "OE", "Ü", "UE", "ß", "ss"};
    char *s = strdup(input);
    for (size_t i = 0; s && i < sizeof(umlauts) / sizeof(umlauts[0]); i += 2) {
        char *t = ll_str_replace_all(s, umlauts[i], umlauts[i + 1]);
        free(s);
        s = t;
    }
    char *id = s ? to_id(s) : NULL;
    free(s);
    return id;
}

int ll_native_add_rule(ll_language *lang, const char *id, const char *name,
                       const char *cat_id, const char *cat_name, const char *type,
                       const char *url, int default_off, int picky,
                       int (*match)(ll_language *, ll_rule *, ll_token *, size_t, const char *,
                                    ll_rule_match_vec *),
                       int (*text_match)(ll_language *, ll_rule *, const char *, ll_sentence *,
                                         size_t, ll_rule_match_vec *),
                       void *data, void (*free_data)(void *), char *err, size_t errsz) {
    ll_native_rule nr;
    memset(&nr, 0, sizeof(nr));
    nr.rule.id = ll_arena_strdup(&lang->arena, id);
    nr.rule.full_id = nr.rule.id;
    nr.rule.name = ll_arena_strdup(&lang->arena, name);
    nr.rule.category_id = ll_arena_strdup(&lang->arena, cat_id);
    nr.rule.category_name = ll_arena_strdup(&lang->arena, cat_name);
    nr.rule.type = ll_arena_strdup(&lang->arena, type);
    nr.rule.url = url ? ll_arena_strdup(&lang->arena, url) : NULL;
    nr.rule.default_off = default_off;
    nr.rule.picky = picky;
    if (!nr.rule.id || !nr.rule.name || !nr.rule.category_id || !nr.rule.category_name ||
        !nr.rule.type || (url && !nr.rule.url)) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    nr.match = match;
    nr.text_match = text_match;
    nr.data = data;
    nr.free_data = free_data;
    if (ll_language_add_native_rule(lang, &nr) != 0) {
        if (free_data && data) free_data(data);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    return 0;
}

static int add_rule(ll_language *lang, const generic_msgs *msgs, const char *id,
                    const char *name, const char *cat_id, const char *cat_name,
                    const char *type, const char *url, int picky,
                    int (*match)(ll_language *, ll_rule *, ll_token *, size_t, const char *, ll_rule_match_vec *),
                    int (*text_match)(ll_language *, ll_rule *, const char *, ll_sentence *, size_t, ll_rule_match_vec *),
                    char *err, size_t errsz) {
    return ll_native_add_rule(lang, id, name, cat_id, cat_name, type, url, 0, picky, match,
                              text_match, (void *)msgs, NULL, err, errsz);
}

int ll_generic_native_rules_init(ll_language *lang, const char *lang_code, char *err,
                                 size_t errsz) {
    if (!lang) return 0;
    const generic_msgs *m = msgs_for_code(lang_code);
    if (!m) return 0;
    int de = m == &MSGS_DE;
    if (add_rule(lang, m, "COMMA_PARENTHESIS_WHITESPACE", m->comma_desc, "TYPOGRAPHY",
                 m->typography_cat, "whitespace", m->comma_url, 0, NULL, comma_whitespace_text_match, err,
                 errsz) != 0)
        return -1;
    if (add_rule(lang, m, de ? "DE_DOUBLE_PUNCTUATION" : "DOUBLE_PUNCTUATION", m->dp_desc, "PUNCTUATION", m->punct_cat,
                 "typographical", m->dp_url, 0, double_punct_match, NULL, err, errsz) != 0)
        return -1;
    if (add_rule(lang, m, "UPPERCASE_SENTENCE_START", m->upper_desc, "CASING", m->casing_cat,
                 "typographical", m->upper_url, 0, NULL, uppercase_sentence_start_match, err,
                 errsz) != 0)
        return -1;
    if (add_rule(lang, m, "WHITESPACE_RULE", m->ws_desc, "TYPOGRAPHY", m->typography_cat,
                 "whitespace", NULL, 0, NULL, whitespace_rule_match, err, errsz) != 0)
        return -1;
    if (m->sent_ws_msg) {
        if (add_rule(lang, m, de ? "DE_SENTENCE_WHITESPACE" : "SENTENCE_WHITESPACE",
                     m->sent_ws_desc, de ? "MISC" : "TYPOGRAPHY",
                     de ? "Sonstiges" : m->typography_cat, "whitespace", m->comma_url, 0, NULL, sentence_whitespace_match,
                     err, errsz) != 0)
            return -1;
    }
    if (m->punct_para_msg) {
        if (add_rule(lang, m, "PUNCTUATION_PARAGRAPH_END", m->punct_para_desc, "PUNCTUATION",
                     m->punct_cat, "grammar", NULL, 1, NULL, punctuation_paragraph_end_match, err,
                     errsz) != 0)
            return -1;
    }
    return 0;
}
