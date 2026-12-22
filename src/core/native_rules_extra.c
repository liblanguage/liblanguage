#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Additional generic LanguageTool Java rules shared across language packs:
 * unpaired brackets/quotes, word repetition, word repetition at sentence
 * start, Spanish question/exclamation marks, Italian whitespace before
 * punctuation, paragraph-level whitespace rules, and readability rules. */

typedef struct {
    const char *desc_repetition;
    const char *desc_repetition_short;
    const char *repetition;
    const char *desc_rep_begin;
    const char *rep_begin_word;
    const char *rep_begin_adv;
    const char *rep_begin_thes;
    const char *desc_unpaired_brackets;
    const char *unpaired_brackets;
    const char *desc_unpaired_quotes;
    const char *desc_ws_punct;
    const char *no_space_before_colon;
    const char *no_space_before_semicolon;
    const char *no_space_before_percentage;
    const char *long_sentence_desc;
    const char *long_sentence_msg;
    const char *long_paragraph_desc;
    const char *long_paragraph_msg;
    const char *empty_line_desc;
    const char *empty_line_msg;
    const char *ws_para_desc;
    const char *ws_para_msg;
    const char *ws_para_begin_desc;
    const char *ws_para_begin_msg;
    const char *para_repeat_desc;
    const char *para_repeat_msg;
    const char *punct_para_desc;
    const char *punct_para_msg;
} extra_msgs;

static const extra_msgs EXTRA_ES = {
    .desc_repetition = "Repetición de una palabra (p. ej. 'soy soy')",
    .desc_repetition_short = "Repetición de una palabra",
    .repetition = "Posible error: repetición de una palabra",
    .desc_rep_begin = "Dos frases consecutivas comienzan con la misma palabra.",
    .rep_begin_word = "Tres frases consecutivas comienzan con la misma palabra.",
    .rep_begin_adv = "Dos frases consecutivas comienzan con el mismo elemento.",
    .rep_begin_thes = "Considere reescribir la frase o usar un sinónimo.",
    .desc_unpaired_brackets =
        "Paréntesis, comillas, signos de exclamación, interrogación y similares desparejados",
    .unpaired_brackets = "Símbolo desparejado: Parece que falta un ‘{0}’.",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Uso de espacio antes de dos puntos, punto y coma y porcentaje.",
    .no_space_before_colon = "No se pone un espacio antes de los dos puntos.",
    .no_space_before_semicolon = "No se pone un espacio antes del punto y coma.",
    .no_space_before_percentage = "No se pone un espacio antes del porcentaje.",
    .long_sentence_desc = "Legibilidad: oración con más de {0} palabras",
    .long_sentence_msg =
        "Esta frase tiene más de {0} palabras. Considere la posibilidad de revisarla.",
    .long_paragraph_desc = "Legibilidad: el párrafo tiene más de {0} palabras",
    .long_paragraph_msg =
        "El párrafo tiene más de {0} palabras. Considere la posibilidad de revisarlo.",
    .empty_line_desc = "Línea vacía",
    .empty_line_msg = "Elimine la línea vacía siguiente y aplique un formato en su lugar",
    .ws_para_desc = "Carácter de espacio al final del párrafo",
    .ws_para_msg = "Elimine el carácter de espacio al final del párrafo.",
    .ws_para_begin_desc = "Carácter de espacio al principio del párrafo",
    .ws_para_begin_msg = "Elimine el carácter de espacio al principio del párrafo.",
    .para_repeat_desc = "El mismo comienzo de párrafo",
    .para_repeat_msg = "El mismo comienzo que el último párrafo",
    .punct_para_desc = "Falta un signo de puntuación al final del párrafo",
    .punct_para_msg = "Añada un signo de puntuación al final del párrafo.",
};

static const extra_msgs EXTRA_GL = {
    .desc_repetition = "Repetición de palabras (por exemplo, «vai vai»)",
    .desc_repetition_short = "Repetición de palabras",
    .repetition = "Posíbel erro tipográfico: hai unha palabra repetida.",
    .desc_rep_begin = "Varias oracións seguidas comezan coa mesma palabra.",
    .rep_begin_word = "Tres oracións seguidas comezan coa mesma palabra.",
    .rep_begin_adv = "Dúas oracións seguidas comezan co mesmo adverbio.",
    .rep_begin_thes = "Considere a posibilidade de reformular a frase ou usar un sinónimo.",
    .desc_unpaired_brackets = "Parénteses, comiñas e símbolos similares desemparellados",
    .unpaired_brackets = "Símbolo desemparellado: Parece que falta «{0}»",
    .desc_unpaired_quotes = "Faltan as outras aspas",
    .desc_ws_punct =
        "Uso de espazos en branco diante de dous puntos, punto e coma ou porcentaxe.",
    .no_space_before_colon = "Non poña espazos antes de dous puntos.",
    .no_space_before_semicolon = "Non poña espazos antes de punto e coma.",
    .no_space_before_percentage = "Non poña espazos antes da porcentaxe.",
    .long_sentence_desc = "Lexibilidade: oración de máis de {0} palabras",
    .long_sentence_msg =
        "Esta oración ten máis de {0} palabras. Considere a posibilidade de partila, "
        "xa que as oracións máis curtas facilitan a lectura.",
    .long_paragraph_desc = "Lexibilidade: parágrafo de máis de {0} palabras",
    .long_paragraph_msg =
        "O parágrafo sobrepasa as {0} palabras de longo. Considere unha revisión.",
    .empty_line_desc = "Liña baleira",
    .empty_line_msg = "Elimine a liña baleira seguinte e utilice formatado no seu lugar",
    .ws_para_desc = "Carácter de espazo ao final do parágrafo",
    .ws_para_msg = "Elimine o carácter de espazo ao final do parágrafo.",
    .ws_para_begin_desc = "Carácter de espazo ao comezo do parágrafo",
    .ws_para_begin_msg = "Elimine o carácter de espazo ao comezo do parágrafo.",
    .para_repeat_desc = "O mesmo comezo do parágrafo",
    .para_repeat_msg = "O mesmo comezo como derradeiro parágrafo",
    .punct_para_desc = "Sen signo de puntuación ao final do parágrafo",
    .punct_para_msg = "Engada un signo de puntuación ao final do parágrafo.",
};

static const extra_msgs EXTRA_IT = {
    .desc_repetition = "Parola ripetuta (es. 'casa casa')",
    .desc_repetition_short = "Ripetizione",
    .repetition = "Possibile errore di battitura: parola ripetuta",
    .desc_rep_begin = "Frasi susseguenti che iniziano con la stessa parola",
    .rep_begin_word = "Tre frasi susseguenti che iniziano con la stessa parola.",
    .rep_begin_adv = "Due frasi susseguenti che iniziano con lo stesso avverbio.",
    .rep_begin_thes =
        "Si consiglia riscrivere la frase usando parole diverse o di trovare un sinonimo.",
    .desc_unpaired_brackets =
        "Non chiusura di parentesi, virgolette e altra punteggiatura simile",
    .unpaired_brackets = "Manca chiusura: \"{0}\" sembra mancare",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Utilizzo dello spazio prima di : ; %",
    .no_space_before_colon = "Non inserire uno spazio prima dei due punti",
    .no_space_before_semicolon = "Non inserire uno spazio prima del punto e virgola",
    .no_space_before_percentage = "Non inserire uno spazio prima del segno di percentuale",
    .long_sentence_desc = "Leggibilità: frase con più di {0} parole",
    .long_sentence_msg =
        "This sentence is over {0} words long at the marked position, consider revising",
    .long_paragraph_desc = "Readability: paragraph over {0} words",
    .long_paragraph_msg = "Paragraph is over {0} words long, consider revising",
    .empty_line_desc = "Linea vuota",
    .empty_line_msg = "Please delete empty line below and use formatting instead",
    .ws_para_desc = "Carattere spazio alla fine del paragrafo",
    .ws_para_msg = "Please delete the space character at the end of the paragraph.",
    .ws_para_begin_desc = "Carattere spazio all'inizio del paragrafo",
    .ws_para_begin_msg = "Please delete the space character at the beginning of the paragraph.",
    .para_repeat_desc = "Same beginning of paragraph",
    .para_repeat_msg = "Same beginning as last paragraph",
    .punct_para_desc = "Non c'è il punto alla fine del paragrafo",
    .punct_para_msg = "Per favore aggiungi un punto alla fine del paragrafo",
};

static const extra_msgs EXTRA_DA = {
    .desc_repetition = "Ordgentagelse (f.eks. 'den den')",
    .desc_repetition_short = "Ordgentagelse",
    .repetition = "Mulig slåfejl: du har gentaget et ord",
    .desc_rep_begin = "På hinanden følgende sætninger der starter med samme ord.",
    .rep_begin_word = "Tre på hinanden følgende sætninger der starter med samme ord.",
    .rep_begin_adv = "To på hinanden følgende sætninger der starter med samme adverbium.",
    .rep_begin_thes =
        "Overvej at omformulere sætningen, eller brug en tesaurus til at finde et synonym.",
    .desc_unpaired_brackets =
        "Ikke parret parenteser, tuborgklammer, citationstegn og lignende symboler",
    .unpaired_brackets = "Ikke parret symbol: \"{0}\" ser ud til at mangle",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Mellemrum for kolon, simikolon og procenttegn.",
    .no_space_before_colon = "Indsæt ikke et mellemrum før kolon",
    .no_space_before_semicolon = "Indsæt ikke et mellemrum før semikolon",
    .no_space_before_percentage = "Indsæt ikke et mellemrum før procenttegn",
    .long_sentence_desc = "Læsbarhed: sætning på over {0} ord",
    .long_sentence_msg =
        "This sentence is over {0} words long at the marked position, consider revising",
    .long_paragraph_desc = "Readability: paragraph over {0} words",
    .long_paragraph_msg = "Paragraph is over {0} words long, consider revising",
    .empty_line_desc = "Empty Line",
    .empty_line_msg = "Please delete empty line below and use formatting instead",
    .ws_para_desc = "Space character at the end of paragraph",
    .ws_para_msg = "Please delete the space character at the end of the paragraph.",
    .ws_para_begin_desc = "Space character at the beginning of paragraph",
    .ws_para_begin_msg = "Please delete the space character at the beginning of the paragraph.",
    .para_repeat_desc = "Same beginning of paragraph",
    .para_repeat_msg = "Same beginning as last paragraph",
    .punct_para_desc = "No punctuation mark at the end of paragraph",
    .punct_para_msg = "Please add a punctuation mark at the end of paragraph",
};

static const extra_msgs EXTRA_SK = {
    .desc_repetition = "Opakovanie slov (napr. 'bude bude')",
    .desc_repetition_short = "Opakovanie slov",
    .repetition = "Možný preklep: zopakovali ste slovo",
    .desc_rep_begin = "Postupné vety začínajúce rovnakým slovom",
    .rep_begin_word = "Tri vety za sebou začínajú na rovnaké slovo.",
    .rep_begin_adv = "Dve vety za sebou začínajú na rovnakú príslovku.",
    .rep_begin_thes =
        "Zvážte napísanie vety inak, alebo použite synonymický slovník pre nájdenie synonymu.",
    .desc_unpaired_brackets = "Nespárované zátvorky, úvodzovky alebo podobné symboly",
    .unpaired_brackets = "Nepárový symbol: zdá sa, že chýba ''{0}''",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Použitie medzery pred čiarkou, bodkočiarkou a percentom.",
    .no_space_before_colon = "Nedávajte medzeru pred dvojbodku",
    .no_space_before_semicolon = "Nedávajte medzeru pred bodkočiarku",
    .no_space_before_percentage = "Nedávajte medzeru pred percento",
    .long_sentence_desc = "Čitateľnosť: veta má viac ako {0} slov.",
    .long_sentence_msg =
        "This sentence is over {0} words long at the marked position, consider revising",
    .long_paragraph_desc = "Readability: paragraph over {0} words",
    .long_paragraph_msg = "Paragraph is over {0} words long, consider revising",
    .empty_line_desc = "Empty Line",
    .empty_line_msg = "Please delete empty line below and use formatting instead",
    .ws_para_desc = "Space character at the end of paragraph",
    .ws_para_msg = "Please delete the space character at the end of the paragraph.",
    .ws_para_begin_desc = "Space character at the beginning of paragraph",
    .ws_para_begin_msg = "Please delete the space character at the beginning of the paragraph.",
    .para_repeat_desc = "Same beginning of paragraph",
    .para_repeat_msg = "Same beginning as last paragraph",
    .punct_para_desc = "No punctuation mark at the end of paragraph",
    .punct_para_msg = "Please add a punctuation mark at the end of paragraph",
};

static const extra_msgs EXTRA_RO = {
    .desc_repetition = "Cuvânt repetat (ex: „voi voi”)",
    .desc_repetition_short = "Cuvânt repetat",
    .repetition = "Posibilă greșeală: ați repetat un cuvânt",
    .desc_rep_begin = "Propoziții succesive încep cu același cuvânt.",
    .rep_begin_word = "Trei propoziții succesive încep cu același cuvânt.",
    .rep_begin_adv = "Două propoziții succesive încep cu același adverb.",
    .rep_begin_thes = "Consider rewording the sentence or use a thesaurus to find a synonym.",
    .desc_unpaired_brackets =
        "Acolade, paranteze, ghilimele sau alte simboluri similare desperecheate",
    .unpaired_brackets = "Unpaired symbol: ''{0}'' seems to be missing",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Use of whitespace before colon, semicolon and percentage.",
    .no_space_before_colon = "Don't put a space before the colon",
    .no_space_before_semicolon = "Don't put a space before the semicolon",
    .no_space_before_percentage = "Don't put a space before the percentage",
    .long_sentence_desc = "Readability: sentence over {0} words",
    .long_sentence_msg =
        "This sentence is over {0} words long at the marked position, consider revising",
    .long_paragraph_desc = "Readability: paragraph over {0} words",
    .long_paragraph_msg = "Paragraph is over {0} words long, consider revising",
    .empty_line_desc = "Empty Line",
    .empty_line_msg = "Please delete empty line below and use formatting instead",
    .ws_para_desc = "Space character at the end of paragraph",
    .ws_para_msg = "Please delete the space character at the end of the paragraph.",
    .ws_para_begin_desc = "Space character at the beginning of paragraph",
    .ws_para_begin_msg = "Please delete the space character at the beginning of the paragraph.",
    .para_repeat_desc = "Same beginning of paragraph",
    .para_repeat_msg = "Same beginning as last paragraph",
    .punct_para_desc = "No punctuation mark at the end of paragraph",
    .punct_para_msg = "Please add a punctuation mark at the end of paragraph",
};

static const extra_msgs EXTRA_EN = {
    .desc_repetition = "Word repetition (e.g. 'will will')",
    .desc_repetition_short = "Word repetition",
    .repetition = "Possible typo: you repeated a word.",
    .desc_rep_begin = "Successive sentences beginning with the same word",
    .rep_begin_word = "Three successive sentences begin with the same word.",
    .rep_begin_adv = "Two successive sentences begin with the same adverb.",
    .rep_begin_thes = "Consider rewording the sentence or use a thesaurus to find a synonym.",
    .desc_unpaired_brackets = "Unpaired braces, brackets, quotation marks and similar symbols",
    .unpaired_brackets = "Unpaired symbol: ''{0}'' seems to be missing",
    .desc_unpaired_quotes = "Unpaired quotation marks",
    .desc_ws_punct = "Use of whitespace before colon, semicolon and percentage.",
    .no_space_before_colon = "Don't put a space before the colon.",
    .no_space_before_semicolon = "Don't put a space before the semicolon.",
    .no_space_before_percentage = "Don't put a space before the percentage.",
    .long_sentence_desc = "Readability: sentence over {0} words",
    .long_sentence_msg =
        "This sentence is over {0} words long. Consider splitting it up, as shorter sentences "
        "make the text easier to read.",
    .long_paragraph_desc = "Readability: paragraph over {0} words",
    .long_paragraph_msg = "This paragraph is over {0} words long here, consider revising it.",
    .empty_line_desc = "Empty Line",
    .empty_line_msg = "Please delete empty line below and use formatting instead",
    .ws_para_desc = "Space character at the end of paragraph",
    .ws_para_msg = "Please delete the space character at the end of the paragraph.",
    .ws_para_begin_desc = "Space character at the beginning of paragraph",
    .ws_para_begin_msg = "Please delete the space character at the beginning of the paragraph.",
    .para_repeat_desc = "Same beginning of paragraph",
    .para_repeat_msg = "Same beginning as last paragraph",
    .punct_para_desc = "No punctuation mark at the end of paragraph",
    .punct_para_msg = "Please add a punctuation mark at the end of paragraph.",
};

static const extra_msgs EXTRA_FR = {
    .desc_unpaired_brackets =
        "Guillemet, parenthèse ou autres symboles similaires fermants ou ouvrants manquants",
    .unpaired_brackets = "Pas de correspondance fermante ou ouvrante pour le caractère « {0} »",
    .long_sentence_desc = "Lisibilité\xC2\xA0: la phrase contient plus de 40 mots",
    .long_sentence_msg =
        "Cette phrase contient plus de {0} mots. Divisez-la afin d’obtenir une phrase plus "
        "concise, et ainsi améliorer la lisibilité de votre texte.",
    .long_paragraph_desc = "Lisibilité : le paragraphe contient plus de 220 mots",
    .long_paragraph_msg =
        "Ce paragraphe contient plus de {0} mots à la position marquée, pensez à le raccourcir.",
};

static const extra_msgs EXTRA_AST = {
    .desc_unpaired_brackets =
        "Paréntesis, comines, esclamaciones, interrogaciones y asemeyaos despareyaos",
    .unpaired_brackets = "Símbolu despareyáu: paez que falta \"{0}\"",
};

static const extra_msgs EXTRA_PT_BR = {
    .desc_repetition = "Repetição de palavra (ex: vai vai)",
    .desc_repetition_short = "Repetição de palavra",
    .repetition = "Possível erro de escrita: você repetiu uma palavra",
    .desc_rep_begin = "Frases seguidas começando com a mesma palavra",
    .rep_begin_word = "Três frases seguidas começam com a mesma palavra.",
    .rep_begin_adv = "Duas frases seguidas começam com o mesmo advérbio.",
    .rep_begin_thes =
        "Considere reformular a frase ou use um dicionário para encontrar um sinônimo.",
    .desc_unpaired_brackets = "Símbolos de chaves, parênteses, colchetes, aspas, etc. sem par",
    .unpaired_brackets = "Símbolo sem par: \"{0}\" aparentemente está ausente",
    .long_sentence_desc = "Legibilidade: frase com mais de {0} palavras",
    .long_sentence_msg =
        "Essa frase possui mais de {0} palavras na posição indicada, considere uma revisão",
    .long_paragraph_desc = "Legibilidade: parágrafo ultrapassa em {0} palavras",
    .long_paragraph_msg = "O parágrafo ultrapassa em {0} palavras, considere uma revisão",
    .empty_line_desc = "Linha vazia",
    .empty_line_msg = "Por favor delete a linha vazia abaixo e use formatação em seu lugar.",
    .ws_para_desc = "Caractere de espaço no fim do parágrafo",
    .ws_para_msg = "Por favor delete o caractere de espaço no fim do parágrafo.",
    .ws_para_begin_desc = "Caractere de espaço no começo do parágrafo",
    .ws_para_begin_msg = "Por favor delete o caractere de espaço no início do parágrafo.",
    .para_repeat_desc = "Mesmo começo do parágrafo",
    .para_repeat_msg = "Mesmo começo que o último parágrafo",
};

static const extra_msgs EXTRA_PT_PT = {
    .desc_repetition = "Repetição de palavras (por exemplo, 'de de')",
    .desc_repetition_short = "Repetição de palavras",
    .repetition = "Possível erro de digitação. Repetiu uma palavra.",
    .desc_rep_begin = "Frases seguidas começadas com a mesma palavra",
    .rep_begin_word = "Três frases seguidas começadas com a mesma palavra",
    .rep_begin_adv = "Duas frases seguidas começadas com o mesmo advérbio",
    .rep_begin_thes = "Considere reescrever a frase, ou procurar sinónimos",
    .desc_unpaired_brackets =
        "Chavetas, parênteses, pontos de exclamação e símbolos semelhantes sem par",
    .unpaired_brackets = "Símbolo sem par: parece faltar ''{0}''",
    .long_sentence_desc = "Legibilidade: frase com mais de {0} palavras",
    .long_sentence_msg = "Na posição marcada, esta frase excede as {0} palavras. Considere rever.",
    .long_paragraph_desc = "Legibilidade: parágrafo excede as {0} palavras",
    .long_paragraph_msg = "O parágrafo tem mais de {0} palavras aqui. Considere rever.",
    .empty_line_desc = "Linhas Vazias",
    .empty_line_msg =
        "Apague a linha em branco abaixo e utilize formatação para dar o espaçamento",
    .ws_para_desc = "Caracteres de espaço no fim do parágrafo.",
    .ws_para_msg = "Apague o caractere de espaço no fim do parágrafo.",
    .ws_para_begin_desc = "Caractere de espaço no início do parágrafo",
    .ws_para_begin_msg = "Apague o espaço de caractere no início do parágrafo.",
    .para_repeat_desc = "Início de parágrafo repetido",
    .para_repeat_msg = "O mesmo começo que o parágrafo anterior",
};

static const extra_msgs EXTRA_DE = {
    .desc_repetition = "Wortwiederholung (z. B. 'als als')",
    .desc_repetition_short = "Wortwiederholung",
    .repetition = "Möglicher Tippfehler: ein Wort wird wiederholt",
    .desc_rep_begin = "Aufeinanderfolgende Sätze beginnen mit dem gleichen Wort",
    .rep_begin_word = "Drei aufeinanderfolgende Sätze beginnen mit dem gleichen Wort.",
    .rep_begin_adv = "Zwei aufeinanderfolgende Sätze beginnen mit dem gleichen Adverb.",
    .rep_begin_thes = "Evtl. können Sie den Satz umformulieren, zum Beispiel, indem Sie ein "
                      "Synonym nutzen.",
    .desc_unpaired_brackets = "Unpaarige Anführungszeichen und Klammern",
    .unpaired_brackets = "Zeichen ohne sein Gegenstück: ''{0}'' scheint zu fehlen",
    .desc_unpaired_quotes = "Unpaarige Anführungszeichen",
    .long_sentence_desc = "Findet lange Sätze",
    .long_sentence_msg = "Dieser Satz hat mehr als {0} Wörter. Kürzen Sie den Satz oder teilen "
                         "Sie ihn, um die Lesbarkeit zu verbessern.",
    .long_paragraph_desc = "Lesbarkeit: Absatz mit mehr als {0} Wörtern",
    .long_paragraph_msg = "Der Absatz hat an dieser Stelle mehr als {0} Wörter und sollte evtl. "
                          "umformuliert werden.",
    .empty_line_desc = "Leere Zeile",
    .empty_line_msg = "Bitte löschen Sie die nachfolgende leere Zeile und nutzen Sie stattdessen "
                      "die Formatierung",
    .ws_para_desc = "Leerzeichen am Absatzende",
    .ws_para_msg = "Bitte löschen Sie das Leerzeichen am Ende des Absatzes.",
    .ws_para_begin_desc = "Leerzeichen am Anfang des Absatzes",
    .ws_para_begin_msg = "Bitte löschen Sie das Leerzeichen am Anfang des Absatzes.",
    .para_repeat_desc = "Gleicher Anfang von aufeinanderfolgenden Absätzen",
    .para_repeat_msg = "Der Absatz beginnt so wie der vorhergehende Absatz",
};

static const extra_msgs EXTRA_CA = {
    .desc_repetition = "Repetició de paraules (p. ex. «mà mà»)",
    .desc_repetition_short = "Repetició de paraules",
    .repetition = "Possible error: heu repetit una paraula",
    .desc_rep_begin = "Frases successives que comencen amb la mateixa paraula",
    .rep_begin_word = "Tres frases successives comencen amb la mateixa paraula.",
    .rep_begin_adv = "Dues frases consecutives comencen amb el mateix element.",
    .rep_begin_thes = "Considereu reescriure la frase o usar un sinònim.",
    .desc_unpaired_brackets = "Claus, cometes, parèntesis i símbols semblants desaparellats",
    .unpaired_brackets = "Símbol sense parella. Afegiu-lo i situeu-lo manualment en el lloc adequat, "
                         "o bé esborreu-lo.",
    .long_sentence_desc = "Llegibilitat: frase amb més de {0} paraules",
    .long_sentence_msg = "Aquesta frase té més de {0} paraules. Considereu revisar-la. Les frases "
                         "més curtes fan el text més llegible.",
};

static const extra_msgs *extra_msgs_for_code(const char *code) {
    if (!code) return NULL;
    if (strcmp(code, "es") == 0) return &EXTRA_ES;
    if (strcmp(code, "gl") == 0) return &EXTRA_GL;
    if (strcmp(code, "it") == 0) return &EXTRA_IT;
    if (strcmp(code, "da") == 0) return &EXTRA_DA;
    if (strcmp(code, "sk") == 0) return &EXTRA_SK;
    if (strcmp(code, "ro") == 0) return &EXTRA_RO;
    if (strcmp(code, "fr") == 0) return &EXTRA_FR;
    if (strcmp(code, "ast") == 0) return &EXTRA_AST;
    if (ll_is_german_code(code)) return &EXTRA_DE;
    if (ll_is_catalan_code(code)) return &EXTRA_CA;
    if (strcmp(code, "pt-BR") == 0) return &EXTRA_PT_BR;
    if (ll_is_portuguese_code(code)) return &EXTRA_PT_PT;
    if (strncmp(code, "en", 2) == 0 && (code[2] == '\0' || code[2] == '-')) return &EXTRA_EN;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Token helpers                                                       */
/* ------------------------------------------------------------------ */

static const void *rule_data(ll_language *lang, ll_rule *rule) {
    if (!lang || !rule) return NULL;
    for (size_t i = 0; i < lang->n_native_rules; i++) {
        if (&lang->native_rules[i].rule == rule) return lang->native_rules[i].data;
    }
    return NULL;
}

static int tok_has_pos(const ll_token *t, const char *pos) {
    if (!t || !pos) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        if (t->readings[i].pos && strcmp(t->readings[i].pos, pos) == 0) return 1;
    }
    return 0;
}

static int tok_has_lemma(const ll_token *t, const char *lemma) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].lemma && strcmp(t->readings[i].lemma, lemma) == 0) return 1;
    return 0;
}

static int tok_has_pos_prefix(const ll_token *t, const char *prefix) {
    if (!t || !prefix) return 0;
    size_t pl = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strncmp(p, prefix, pl) == 0) return 1;
    }
    return 0;
}

static int tok_has_partial_pos(const ll_token *t, const char *sub) {
    if (!t || !sub) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strstr(p, sub) != NULL) return 1;
    }
    return 0;
}

static int tok_is_sent_start(const ll_token *t) {
    return t && (t->sent_start || tok_has_pos(t, "SENT_START"));
}

static int tok_is_sentence_end(const ll_token *t) {
    return t && t->sent_end;
}

static int cp_in(const uint32_t *cps, size_t n, uint32_t cp) {
    for (size_t i = 0; i < n; i++)
        if (cps[i] == cp) return 1;
    return 0;
}

/* Java StringTools.isPunctuationMark: [\p{IsPunctuation}'] as whole token. */
int ll_native_is_punctuation_mark(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    return ll_utf8_is_punctuation(cp) || cp == '\'';
}

static int str_first_is_letter(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    return k > 0 && ll_utf8_is_letter(cp);
}

/* Java AnalyzedTokenReadings.isNonWord: token matches
 * [.?!…:;,~’'"„“”»«‚‘›‹()\[\]\-–—*×∗·+÷/=] (one codepoint). */
static int str_is_nonword_token(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    if (cp < 0x80) {
        return strchr(".?!:;,~'\"()[]-–—*×∗·+÷/=", (int)cp) != NULL && cp != 0;
    }
    static const uint32_t cps[] = {0x2026, 0x2019, 0x201E, 0x201C, 0x201D, 0x00BB, 0x00AB,
                                   0x201A, 0x2018, 0x203A, 0x2039, 0x2013, 0x2014, 0x00D7,
                                   0x2217, 0x00B7, 0x00F7};
    return cp_in(cps, sizeof(cps) / sizeof(cps[0]), cp);
}

static int is_ws_cp2(uint32_t cp) {
    if (cp < 0x80)
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v';
    return ll_utf8_is_space(cp) || cp == 0x00A0 || cp == 0x200B || cp == 0xFEFF || cp == 0x202F;
}

/* Emulates isWhitespaceBefore() for a token without whitespace tokens. */
static int tok_ws_before(const ll_sentence *s, const char *text, const ll_token *tokens, size_t i) {
    if (i == 0) return 0;
    if (i > 1) return tokens[i].whitespace_before;
    if (!s || !text) return 0;
    size_t p = s->start;
    if (tokens[i].start <= p) return 0;
    while (p < tokens[i].start) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0) break;
        if (is_ws_cp2(cp)) return 1;
        p += k;
    }
    return 0;
}

/* True if the token equals one of the given strings. */
static int str_in(const char *s, const char *const *list, size_t n) {
    if (!s) return 0;
    for (size_t i = 0; i < n; i++)
        if (list[i] && strcmp(s, list[i]) == 0) return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Unpaired brackets (GenericUnpairedBracketsRule)                    */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *const *start;
    const char *const *end;
    size_t n;
    enum { UNPAIRED_GENERIC, UNPAIRED_SPANISH, UNPAIRED_CATALAN } variant;
    const extra_msgs *msgs;
} unpaired_cfg;

typedef struct {
    const char *symbol;
    size_t start;
    size_t sentence_idx;
    int closing;
    int rule_index;
} bracket_loc;

typedef struct {
    bracket_loc *items;
    size_t n, cap;
} bracket_stack;

static int tok_is_nonword(const ll_token *t);

static int bracket_push(bracket_stack *st, const char *symbol, size_t start,
                        size_t sentence_idx, int closing, int rule_index) {
    if (st->n == st->cap) {
        size_t nc = st->cap ? st->cap * 2 : 16;
        bracket_loc *ni = (bracket_loc *)realloc(st->items, nc * sizeof(bracket_loc));
        if (!ni) return -1;
        st->items = ni;
        st->cap = nc;
    }
    bracket_loc *l = &st->items[st->n++];
    l->symbol = symbol;
    l->start = start;
    l->sentence_idx = sentence_idx;
    l->closing = closing;
    l->rule_index = rule_index;
    return 0;
}

static int bracket_index_of(const char *const *list, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++)
        if (list[i] && strcmp(list[i], s) == 0) return (int)i;
    return -1;
}

static int bracket_contains(const char *const *list, size_t n, const char *s) {
    return bracket_index_of(list, n, s) >= 0;
}

/* Java regex \p{Punct} for ASCII (plus ellipsis/dashes where requested). */
static int str_is_ascii_punct_cp(uint32_t cp) {
    return (cp >= '!' && cp <= '/') || (cp >= ':' && cp <= '@') ||
           (cp >= '[' && cp <= '`') || (cp >= '{' && cp <= '~');
}

static int bracket_punct_matches(const char *s, int include_ellipsis) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    if (str_is_ascii_punct_cp(cp)) return 1;
    if (include_ellipsis && (cp == 0x2026 || cp == 0x2013 || cp == 0x2014)) return 1;
    return 0;
}

/* PUNCTUATION_NO_DOT: [ldmnstLDMNST]'|[–—\p{Punct}&&[^.]] */
static int bracket_punct_no_dot(const char *s) {
    if (!s) return 0;
    if (strlen(s) == 2 && strchr("ldmnstLDMNST", s[0]) && s[1] == '\'') return 1;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    if (cp == 0x2013 || cp == 0x2014) return 1;
    if (cp == '.') return 0;
    return str_is_ascii_punct_cp(cp);
}

static int numerals_en_match(const char *s) {
    if (!s || !*s) return 0;
    /* First alternative: \d{1,2}?[a-z']* (case-insensitive, whole string). */
    size_t i = 0;
    while (i < strlen(s) && s[i] >= '0' && s[i] <= '9' && i < 3) i++;
    if (i >= 1 && i <= 2) {
        size_t j = i;
        while (s[j]) {
            char c = s[j];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '\'')) break;
            j++;
        }
        if (s[j] == '\0') return 1;
    }
    /* Second alternative: M*(D?C{0,3}|C[DM])(L?X{0,3}|X[LC])(V?I{0,3}|I[VX])$ */
    /* Enumerate the short string via recursion-like loops. */
    size_t len = strlen(s);
    for (size_t m = 0; m <= 4 && m <= len; m++) {
        int ok = 1;
        for (size_t q = 0; q < m; q++)
            if (s[q] != 'm' && s[q] != 'M') { ok = 0; break; }
        if (!ok) continue;
        size_t p = m;
        /* (D?C{0,3}|C[DM]) */
        for (int alt = 0; alt < 2; alt++) {
            size_t q = p;
            if (alt == 0) {
                if (q < len && (s[q] == 'd' || s[q] == 'D')) q++;
                size_t c = 0;
                while (q < len && (s[q] == 'c' || s[q] == 'C') && c < 3) { q++; c++; }
            } else {
                if (q + 1 < len && (s[q] == 'c' || s[q] == 'C') &&
                    (s[q + 1] == 'd' || s[q + 1] == 'D' || s[q + 1] == 'm' || s[q + 1] == 'M'))
                    q += 2;
                else
                    continue;
            }
            /* (L?X{0,3}|X[LC]) */
            for (int alt2 = 0; alt2 < 2; alt2++) {
                size_t r = q;
                if (alt2 == 0) {
                    if (r < len && (s[r] == 'l' || s[r] == 'L')) r++;
                    size_t x = 0;
                    while (r < len && (s[r] == 'x' || s[r] == 'X') && x < 3) { r++; x++; }
                } else {
                    if (r + 1 < len && (s[r] == 'x' || s[r] == 'X') &&
                        (s[r + 1] == 'l' || s[r + 1] == 'L' || s[r + 1] == 'c' || s[r + 1] == 'C'))
                        r += 2;
                    else
                        continue;
                }
                /* (V?I{0,3}|I[VX]) */
                for (int alt3 = 0; alt3 < 2; alt3++) {
                    size_t t = r;
                    if (alt3 == 0) {
                        if (t < len && (s[t] == 'v' || s[t] == 'V')) t++;
                        size_t ii = 0;
                        while (t < len && (s[t] == 'i' || s[t] == 'I') && ii < 3) { t++; ii++; }
                    } else {
                        if (t + 1 < len && (s[t] == 'i' || s[t] == 'I') &&
                            (s[t + 1] == 'v' || s[t + 1] == 'V' || s[t + 1] == 'x' || s[t + 1] == 'X'))
                            t += 2;
                        else
                            continue;
                    }
                    if (t == len) return 1;
                }
            }
        }
    }
    return 0;
}

static int unpaired_is_no_exception_generic(const char *token, const ll_token *tokens, size_t n,
                                            size_t i, const char *text,
                                            const ll_sentence *sentences, size_t sentence_idx) {
    if (i > 0) {
        const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
        if ((strncmp(prev, "http://", 7) == 0 || strncmp(prev, "https://", 8) == 0) &&
            strchr(prev, '('))
            return 0;
    }
    if (i >= 2) {
        const char *pp = tokens[i - 2].text ? tokens[i - 2].text : "";
        const char *pv = tokens[i - 1].text ? tokens[i - 1].text : "";
        if ((strcmp(pp, ":") == 0 || strcmp(pp, ";") == 0) && strcmp(pv, "-") == 0 &&
            (strcmp(token, ")") == 0 || strcmp(token, "(") == 0))
            return 0;
    }
    if (i >= 1) {
        const char *pv = tokens[i - 1].text ? tokens[i - 1].text : "";
        int ws_before = tok_ws_before(&sentences[sentence_idx], text, tokens, i);
        if ((strcmp(pv, ":") == 0 || strcmp(pv, ";") == 0) && !ws_before &&
            (strcmp(token, ")") == 0 || strcmp(token, "(") == 0))
            return 0;
    }
    return 1;
}

/* Spanish and Catalan */
static int unpaired_is_no_exception_spanish(const char *token, const ll_token *tokens, size_t n,
                                            size_t i, const char *text, const ll_sentence *sentences,
                                            size_t sentence_idx, int catalan) {
    if (i < 1) return 1;
    if (catalan && (tok_has_pos_prefix(&tokens[i], "NP") ||
                    tok_has_pos_prefix(&tokens[i], "allow_saxon_genitive")))
        return 0;
    if (!unpaired_is_no_exception_generic(token, tokens, n, i, text, sentences, sentence_idx))
        return 0;
    if ((strcmp(token, "’") == 0 || strcmp(token, "'") == 0) &&
        (tok_has_pos_prefix(&tokens[i], "N") || tok_has_pos_prefix(&tokens[i], "A") ||
         (!catalan && tok_has_pos(&tokens[i], "_allow_apostrophe"))))
        return 0;
    if (!catalan && i + 1 < n && (strcmp(token, "'") == 0 || strcmp(token, "’") == 0) && tokens[i + 1].text &&
        strcasecmp(tokens[i + 1].text, "s") == 0)
        return 0;
    if ((strcmp(token, "\"") == 0 || strcmp(token, "'") == 0) && i >= 1) {
        const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
        /* NUMBER = \d[\d., ]+\d|\d{1,2} */
        int num = 0;
        size_t pl = strlen(prev);
        if (pl == 1 && prev[0] >= '0' && prev[0] <= '9') num = 1;
        if (pl == 2 && prev[0] >= '0' && prev[0] <= '9' && prev[1] >= '0' && prev[1] <= '9')
            num = 1;
        if (!num && pl >= 3 && prev[0] >= '0' && prev[0] <= '9' &&
            prev[pl - 1] >= '0' && prev[pl - 1] <= '9') {
            int ok = 1;
            for (size_t k = 1; k + 1 < pl; k++) {
                char c = prev[k];
                if (!((c >= '0' && c <= '9') || c == '.' || c == ',' || c == ' ')) {
                    ok = 0;
                    break;
                }
            }
            if (ok) num = 1;
        }
        int ws_before = tok_ws_before(&sentences[sentence_idx], text, tokens, i);
        if (num && !ws_before &&
            ((i > 2 && (strstr(tokens[i - 2].text ? tokens[i - 2].text : "", "º") ||
                        strstr(tokens[i - 2].text ? tokens[i - 2].text : "", "°"))) ||
             (i > 4 && (strstr(tokens[i - 4].text ? tokens[i - 4].text : "", "º") ||
                        strstr(tokens[i - 4].text ? tokens[i - 4].text : "", "°")))))
            return 0;
    }
    if (i == 1 && strcmp(token, "»") == 0) return 0;
    if (i > 1 && strcmp(token, ")") == 0) {
        int has_open = 0;
        size_t k = 1;
        while (i > k) {
            const char *t = tokens[i - k].text ? tokens[i - k].text : "";
            if (strcmp(t, ")") == 0) break;
            if (strcmp(t, "(") == 0) {
                has_open = 1;
                break;
            }
            k++;
        }
        if (!has_open) {
            const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
            size_t pl = strlen(prev);
            int valid = 0;
            if (pl > 0) {
                if (pl == 1 && ((prev[0] >= 'a' && prev[0] <= 'z') ||
                                (prev[0] >= 'A' && prev[0] <= 'Z')))
                    valid = 1;
                else {
                    valid = 1;
                    for (size_t q = 0; q < pl; q++) {
                        if (!(prev[q] >= '0' && prev[q] <= '9')) {
                            valid = 0;
                            break;
                        }
                    }
                }
            }
            if (valid) return 0;
        }
    }
    return 1;
}

static int unpaired_is_no_exception(const unpaired_cfg *cfg, const char *token,
                                    const ll_token *tokens, size_t n, size_t i, const char *text,
                                    const ll_sentence *sentences, size_t sentence_idx) {
    if (cfg->variant != UNPAIRED_GENERIC)
        return unpaired_is_no_exception_spanish(token, tokens, n, i, text, sentences,
                                                sentence_idx, cfg->variant == UNPAIRED_CATALAN);
    return unpaired_is_no_exception_generic(token, tokens, n, i, text, sentences, sentence_idx);
}

static int ends_like_real_sentence(const char *text, const ll_sentence *s) {
    if (!text || !s) return 0;
    size_t a = s->start, b = s->end;
    while (a < b) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + a, &cp);
        if (k == 0 || !is_ws_cp2(cp)) break;
        a += k;
    }
    while (b > a) {
        uint32_t cp = 0;
        /* Find last codepoint start. */
        size_t p = b - 1;
        while (p > a && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0 || p + k != b) break;
        if (!is_ws_cp2(cp)) break;
        b = p;
    }
    if (b <= a) return 0;
    char last = text[b - 1];
    return last == '.' || last == '?' || last == '!';
}

/* Build message by replacing {0} with otherSymbol (MessageFormat). */
static char *format_unpaired_msg(const char *pattern, const char *other) {
    if (!pattern) return strdup("");
    const char *pos = strstr(pattern, "{0}");
    if (!pos) return strdup(pattern);
    size_t pre = (size_t)(pos - pattern);
    size_t ol = strlen(other ? other : "");
    size_t post = strlen(pos + 3);
    char *out = (char *)malloc(pre + ol + post + 1);
    if (!out) return NULL;
    memcpy(out, pattern, pre);
    memcpy(out + pre, other ? other : "", ol);
    memcpy(out + pre + ol, pos + 3, post + 1);
    /* MessageFormat: '' is an escaped apostrophe. */
    char *w = out;
    for (const char *r = out; *r; r++) {
        *w++ = *r;
        if (r[0] == '\'' && r[1] == '\'') r++;
    }
    *w = '\0';
    return out;
}

typedef struct {
    ll_rule_match m;
    size_t sentence_idx;
} pending_match;

typedef struct {
    pending_match *items;
    size_t n, cap;
} pending_vec;

static void pending_free(pending_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) {
        free(v->items[i].m.rule_id);
        free(v->items[i].m.message);
        free(v->items[i].m.short_message);
        if (v->items[i].m.suggestions) {
            for (size_t k = 0; k < v->items[i].m.n_suggestions; k++)
                free(v->items[i].m.suggestions[k]);
            free(v->items[i].m.suggestions);
        }
    }
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static int pending_push(pending_vec *v, ll_rule *rule, size_t from, size_t to,
                        const char *message, size_t sentence_idx,
                        const char *const *suggestions, size_t n_suggestions) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        pending_match *ni = (pending_match *)realloc(v->items, nc * sizeof(pending_match));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    pending_match *pm = &v->items[v->n++];
    memset(pm, 0, sizeof(*pm));
    pm->m.rule = rule;
    pm->m.from = from;
    pm->m.to = to;
    pm->m.message = strdup(message ? message : "");
    pm->m.short_message = strdup("");
    if (n_suggestions > 0) {
        pm->m.suggestions = (char **)calloc(n_suggestions, sizeof(char *));
        if (pm->m.suggestions) {
            size_t made = 0;
            for (; made < n_suggestions; made++) {
                pm->m.suggestions[made] = strdup(suggestions[made]);
                if (!pm->m.suggestions[made]) break;
            }
            pm->m.n_suggestions = made;
        }
    }
    pm->sentence_idx = sentence_idx;
    if (!pm->m.message || !pm->m.short_message ||
        (n_suggestions > 0 && !pm->m.suggestions))
        return -1;
    return 0;
}

static void pending_remove_at(pending_vec *v, size_t idx) {
    if (idx >= v->n) return;
    pending_match *pm = &v->items[idx];
    free(pm->m.rule_id);
    free(pm->m.message);
    free(pm->m.short_message);
    if (pm->m.suggestions) {
        for (size_t k = 0; k < pm->m.n_suggestions; k++) free(pm->m.suggestions[k]);
        free(pm->m.suggestions);
    }
    for (size_t i = idx + 1; i < v->n; i++) v->items[i - 1] = v->items[i];
    v->n--;
    /* Adjust rule_index values stored in the rule match stack by caller:
     * Java removes at index and leaves stored indexes untouched; we keep the
     * same behaviour because the caller compares against the current size. */
}

/* Creates a pending match for a bracket symbol, applying the ruleMatchStack
 * cancellation logic. Returns 0 normally. */
static int unpaired_create_match(const unpaired_cfg *cfg, ll_rule *rule, pending_vec *matches,
                                 bracket_stack *rule_stack, const char *symbol, size_t start,
                                 size_t sentence_idx, const char *text,
                                 const ll_sentence *sentences, size_t n_sentences) {
    if (rule_stack->n > 0) {
        int idx = bracket_index_of(cfg->end, cfg->n, symbol);
        if (idx >= 0) {
            bracket_loc *rloc = &rule_stack->items[rule_stack->n - 1];
            if (rloc->symbol && strcmp(rloc->symbol, cfg->start[idx]) == 0) {
                if (matches->n > (size_t)rloc->rule_index) {
                    pending_remove_at(matches, (size_t)rloc->rule_index);
                    rule_stack->n--;
                    return 0;
                }
            }
        }
    }
    if (bracket_push(rule_stack, symbol, start, sentence_idx, 0, (int)matches->n) != 0) return -1;
    const char *other = NULL;
    int idx1 = bracket_index_of(cfg->start, cfg->n, symbol);
    if (idx1 >= 0)
        other = cfg->end[idx1];
    else {
        int idx2 = bracket_index_of(cfg->end, cfg->n, symbol);
        if (idx2 >= 0) other = cfg->start[idx2];
    }
    if (!other) other = "";
    char *msg = format_unpaired_msg(cfg->msgs->unpaired_brackets, other);
    if (!msg) return -1;
    /* Context exceptions for "a)" / "b) foo item" */
    size_t full_len = text ? strlen(text) : 0;
    if (start + strlen(symbol) < full_len) {
        if (start >= 2 && start + strlen(symbol) < full_len) {
            if (strcmp(symbol, ")") == 0 && strlen(symbol) == 1) {
                if (text[start - 2] == '\n' && isalpha((unsigned char)text[start - 1]) &&
                    text[start] == ')') {
                    free(msg);
                    return 0;
                }
            }
        } else if (start >= 1) {
            if (strcmp(symbol, ")") == 0 && strlen(symbol) == 1) {
                if (isalpha((unsigned char)text[start - 1]) && text[start] == ')') {
                    free(msg);
                    return 0;
                }
            }
        }
    }
    const char *sugs[2] = {NULL, NULL};
    size_t n_sugs = 0;
    char *s1 = NULL, *s2 = NULL;
    if (cfg->variant != UNPAIRED_GENERIC) {
        int closing = bracket_index_of(cfg->end, cfg->n, symbol) >= 0 &&
                      bracket_index_of(cfg->start, cfg->n, symbol) < 0;
        /* symbolType comes from the locator: opening if matched start only. */
        const char *left = cfg->start[0];
        (void)left;
        size_t ol = strlen(other), sl = strlen(symbol);
        s1 = (char *)malloc(ol + sl + 1);
        if (s1) {
            if (closing) {
                memcpy(s1, other, ol);
                memcpy(s1 + ol, symbol, sl);
            } else {
                memcpy(s1, symbol, sl);
                memcpy(s1 + sl, other, ol);
            }
            s1[ol + sl] = '\0';
            sugs[0] = s1;
            n_sugs = 1;
        }
        s2 = strdup("");
        if (s2) sugs[n_sugs++] = s2;
    }
    int rc = pending_push(matches, rule, start, start + strlen(symbol), msg, sentence_idx, sugs,
                          n_sugs);
    free(msg);
    free(s1);
    free(s2);
    return rc;
}

static int unpaired_brackets_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                        ll_sentence *sentences, size_t n_sentences,
                                        ll_rule_match_vec *out) {
    const unpaired_cfg *cfg = (const unpaired_cfg *)rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    bracket_stack symbol_stack = {0};
    bracket_stack rule_stack = {0};
    pending_vec matches = {0};
    int rc = 0;
    for (size_t si = 0; si < n_sentences && rc == 0; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        for (size_t i = 1; i < nt && rc == 0; i++) {
            const char *token = tokens[i].text ? tokens[i].text : "";
            for (size_t j = 0; j < cfg->n; j++) {
                int is_start = strcmp(token, cfg->start[j]) == 0;
                int is_end = strcmp(token, cfg->end[j]) == 0;
                if (!is_start && !is_end) continue;
                /* fillSymbolStack */
                int preceded_ws = 1;
                if (strcmp(cfg->start[j], cfg->end[j]) == 0) {
                    const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
                    preceded_ws = tok_is_sent_start(&tokens[i - 1]) ||
                                  tok_ws_before(s, text, tokens, i) ||
                                  bracket_punct_no_dot(prev) ||
                                  bracket_contains(cfg->start, cfg->n, prev);
                }
                int special_case = 1;
                if (i + 1 < nt && strcmp(cfg->start[j], cfg->end[j]) == 0) {
                    const char *next = tokens[i + 1].text ? tokens[i + 1].text : "";
                    const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
                    int prev_ends_dash = strlen(prev) > 0 && prev[strlen(prev) - 1] == '-';
                    int next_starts_dash = next[0] == '-';
                    int next_ws_before = tok_ws_before(s, text, tokens, i + 1);
                    special_case = next_ws_before || bracket_punct_matches(next, 1) ||
                                   bracket_contains(cfg->end, cfg->n, next) || prev_ends_dash ||
                                   next_starts_dash || strcmp(next, "s") == 0;
                }
                int no_exception =
                    unpaired_is_no_exception(cfg, token, tokens, nt, i, text, sentences, si);
                if (no_exception && preceded_ws && strcmp(token, cfg->start[j]) == 0) {
                    if (bracket_push(&symbol_stack, cfg->start[j], tokens[i].start, si, 0, 0) !=
                        0) {
                        rc = -1;
                        break;
                    }
                    break; /* return true */
                } else if (no_exception && (special_case || tok_is_sentence_end(&tokens[i])) &&
                           strcmp(token, cfg->end[j]) == 0) {
                    int skip = 0;
                    if (strcmp(cfg->end[j], ")") == 0) {
                        const char *prev = i > 0 ? (tokens[i - 1].text ? tokens[i - 1].text : "") : "";
                        int top_is_paren = symbol_stack.n > 0 && symbol_stack.items[symbol_stack.n - 1].symbol &&
                                           strcmp(symbol_stack.items[symbol_stack.n - 1].symbol, "(") == 0;
                        if (i > 2 && (tok_is_sent_start(&tokens[i - 3]) ||
                                      tok_ws_before(s, text, tokens, i - 2)) &&
                            strcmp(prev, ".") == 0 &&
                            numerals_en_match(tokens[i - 2].text ? tokens[i - 2].text : "") &&
                            !top_is_paren)
                            skip = 1;
                        else if (i > 1 && numerals_en_match(prev) && !top_is_paren)
                            skip = 1;
                    }
                    if (!skip) {
                        if (symbol_stack.n == 0) {
                            if (bracket_push(&symbol_stack, cfg->end[j], tokens[i].start, si, 1,
                                             0) != 0) {
                                rc = -1;
                                break;
                            }
                            break;
                        } else if (strcmp(symbol_stack.items[symbol_stack.n - 1].symbol,
                                          cfg->start[j]) == 0) {
                            symbol_stack.n--;
                            break;
                        } else {
                            int count = 0;
                            for (size_t q = 0; q < cfg->n; q++)
                                if (strcmp(cfg->end[q], cfg->end[j]) == 0) count++;
                            if (count == 1 || j == cfg->n - 1) {
                                if (bracket_push(&symbol_stack, cfg->end[j], tokens[i].start, si, 1,
                                                 0) != 0) {
                                    rc = -1;
                                    break;
                                }
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    if (rc == 0) {
        int is_symmetric = 0;
        size_t ss = symbol_stack.n;
        if (ss > 2 && ss % 2 == 1) {
            is_symmetric = 1;
            for (size_t i = 0; i < ss / 2; i++) {
                int a = bracket_index_of(cfg->start, cfg->n,
                                         symbol_stack.items[i].symbol);
                int b = bracket_index_of(cfg->end, cfg->n,
                                         symbol_stack.items[ss - 1 - i].symbol);
                if (a != b) {
                    is_symmetric = 0;
                    break;
                }
            }
        }
        if (is_symmetric) {
            bracket_loc *loc = &symbol_stack.items[ss / 2];
            if (unpaired_create_match(cfg, rule, &matches, &rule_stack, loc->symbol, loc->start,
                                      loc->sentence_idx, text, sentences, n_sentences) != 0)
                rc = -1;
        } else {
            for (size_t i = 0; i < symbol_stack.n && rc == 0; i++) {
                bracket_loc *loc = &symbol_stack.items[i];
                size_t before = matches.n;
                if (unpaired_create_match(cfg, rule, &matches, &rule_stack, loc->symbol,
                                          loc->start, loc->sentence_idx, text, sentences,
                                          n_sentences) != 0) {
                    rc = -1;
                    break;
                }
                if (matches.n > before) {
                    pending_match *pm = &matches.items[matches.n - 1];
                    int add = loc->closing ||
                              ends_like_real_sentence(text, &sentences[loc->sentence_idx]) ||
                              (n_sentences - 1 > loc->sentence_idx);
                    if (!add) pending_remove_at(&matches, matches.n - 1);
                    (void)pm;
                }
            }
        }
    }
    if (rc == 0) {
        for (size_t i = 0; i < matches.n; i++) {
            ll_rule_match *m = &matches.items[i].m;
            const char *sugs[4];
            size_t ns = m->n_suggestions < 4 ? m->n_suggestions : 4;
            for (size_t k = 0; k < ns; k++) sugs[k] = m->suggestions[k];
            if (ll_native_push_match(out, rule, m->from, m->to, m->message, m->short_message, sugs,
                                     ns) != 0) {
                rc = -1;
                break;
            }
        }
    }
    pending_free(&matches);
    free(symbol_stack.items);
    free(rule_stack.items);
    return rc;
}

/* ------------------------------------------------------------------ */
/* English unpaired quotes (GenericUnpairedQuotesRule)                */
/* ------------------------------------------------------------------ */

typedef struct {
    const extra_msgs *msgs;
    const char *const *start;
    const char *const *end;
    size_t n;
    int english; /* apostrophes are recognized by their tags */
} quotes_cfg;

typedef struct {
    const char *symbol;
    size_t start;
    size_t sentence_idx;
} quote_loc;

typedef struct {
    quote_loc *items;
    size_t n, cap;
} quote_vec;

static int quote_push(quote_vec *v, const char *symbol, size_t start, size_t sentence_idx) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 16;
        quote_loc *ni = (quote_loc *)realloc(v->items, nc * sizeof(quote_loc));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n].symbol = symbol;
    v->items[v->n].start = start;
    v->items[v->n].sentence_idx = sentence_idx;
    v->n++;
    return 0;
}

static int quote_index_of(const quote_vec *v, const char *symbol) {
    for (size_t i = 0; i < v->n; i++)
        if (v->items[i].symbol && strcmp(v->items[i].symbol, symbol) == 0) return (int)i;
    return -1;
}

static const char *const EN_QUOTE_START[] = {"“", "\"", "'", "‘"};
static const char *const EN_QUOTE_END[] = {"”", "\"", "'", "’"};

static const char *const DE_QUOTE_START[] = {"„", "»", "«", "\"", "'", "‚", "›", "‹"};
static const char *const DE_QUOTE_END[] = {"“", "«", "»", "\"", "'", "‘", "‹", "›"};

static int quote_is_not_quote(const quotes_cfg *cfg, const ll_sentence *s, const char *text, const ll_token *tokens,
                              size_t nt, size_t i, size_t j) {
    int prev_sent_start = tok_is_sent_start(&tokens[i - 1]);
    int cur_ws = tok_ws_before(s, text, tokens, i);
    int next_ws = i < nt - 1 ? tok_ws_before(s, text, tokens, i + 1) : 0;
    if ((prev_sent_start || cur_ws) && (i >= nt - 1 || next_ws)) return 1;
    if (strcmp(cfg->end[j], cfg->start[j]) == 0) {
        if (i < nt - 1 && !cur_ws && !next_ws) {
            const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
            const char *next = tokens[i + 1].text ? tokens[i + 1].text : "";
            /* PUNCTUATION = [\p{Punct}…–—&&[^"'_]] */
            int prev_ok = (bracket_punct_matches(prev, 1) && strcmp(prev, "\"") != 0 &&
                           strcmp(prev, "'") != 0 && strcmp(prev, "_") != 0);
            int next_ok = (bracket_punct_matches(next, 1) && strcmp(next, "\"") != 0 &&
                           strcmp(next, "'") != 0 && strcmp(next, "_") != 0);
            if (prev_ok && strcmp(next, ".") != 0 && next_ok) return 1;
        }
    }
    return 0;
}

static int quote_is_start_symbol_before(const char *const *start, size_t ns, const ll_token *tokens,
                                        const char *text, const ll_sentence *s, size_t nt,
                                        size_t i) {
    const char *cur = tokens[i].text ? tokens[i].text : "";
    for (size_t j = i - 1; j > 0; j--) {
        const char *tj = tokens[j].text ? tokens[j].text : "";
        if (strcmp(cur, tj) != 0 && bracket_contains(start, ns, tj)) {
            if (tok_is_sent_start(&tokens[j - 1]) || tok_ws_before(s, text, tokens, j)) return 1;
        } else {
            return 0;
        }
    }
    return 1;
}

static int quote_is_opening(const quotes_cfg *cfg, const ll_token *tokens, const char *text, const ll_sentence *s,
                            size_t nt, size_t i) {
    const char *const *start = cfg->start, *const *end = cfg->end;
    size_t ns = cfg->n;
    const char *token = tokens[i].text ? tokens[i].text : "";
    for (size_t j = 0; j < ns; j++) {
        if (strcmp(start[j], token) != 0) continue;
        if (quote_is_not_quote(cfg, s, text, tokens, nt, i, j)) return 0;
        if (bracket_contains(end, ns, start[j])) {
            int cur_ws = tok_ws_before(s, text, tokens, i);
            int next_ws = i < nt - 1 ? tok_ws_before(s, text, tokens, i + 1) : 0;
            const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
            const char *next = i < nt - 1 ? (tokens[i + 1].text ? tokens[i + 1].text : "") : "";
            int next_punct_mark = next[0] && !next[1] &&
                                  (next[0] == '?' || next[0] == '.' || next[0] == '!' ||
                                   next[0] == ',');
            int prev_punct = bracket_punct_matches(prev, 1) && strcmp(prev, "\"") != 0 &&
                             strcmp(prev, "'") != 0 && strcmp(prev, "_") != 0;
            size_t prev_len = strlen(prev);
            int prev_dash = prev_len > 0 && prev[prev_len - 1] == '-';
            if (tok_is_sent_start(&tokens[i - 1]) || cur_ws ||
                (i < nt - 1 && !next_ws &&
                 ((!next_punct_mark && prev_punct) || prev_dash)) ||
                quote_is_start_symbol_before(start, ns, tokens, text, s, nt, i))
                return 1;
            return 0;
        }
        return 1;
    }
    return 0;
}

static int quote_is_open_symbol_present(const quotes_cfg *cfg, const quote_vec *opening, size_t j) {
    if (strcmp(cfg->end[j], cfg->start[j]) != 0) return 0;
    for (size_t i = 0; i < opening->n; i++) {
        if (opening->items[i].symbol && strcmp(cfg->end[j], opening->items[i].symbol) == 0)
            return 1;
    }
    return 0;
}

static int quote_is_closing(const quotes_cfg *cfg, const ll_token *tokens, const char *text, const ll_sentence *s,
                            size_t nt, size_t i, const quote_vec *opening) {
    const char *const *end = cfg->end;
    size_t ns = cfg->n;
    const char *token = tokens[i].text ? tokens[i].text : "";
    for (size_t j = 0; j < ns; j++) {
        if (strcmp(end[j], token) != 0) continue;
        if (quote_is_not_quote(cfg, s, text, tokens, nt, i, j) && !quote_is_open_symbol_present(cfg, opening, j))
            return 0;
        return 1;
    }
    return 0;
}

/* isNotBeginningApostrophe(), isNotEndingApostrophe() */
static int quote_not_apostrophe(const quotes_cfg *cfg, const ll_sentence *s, const char *text,
                                size_t i, int ending) {
    const ll_token *t = &s->tokens[i];
    if (cfg->english)
        return !tok_has_pos(t, "_apostrophe_contraction_") && !tok_has_pos(t, "POS") &&
               !tok_has_pos(t, "NNP");
    if (strcmp(t->text, "'") != 0 && strcmp(t->text, "‘") != 0 && strcmp(t->text, "’") != 0)
        return 1;
    if (ending)
        return tok_ws_before(s, text, s->tokens, i) || tok_is_nonword(&s->tokens[i - 1]);
    return i + 1 >= s->n_tokens || tok_is_nonword(&s->tokens[i + 1]) ||
           tok_ws_before(s, text, s->tokens, i + 1);
}

static const char *quote_corresponding(const char *const *start, const char *const *end, size_t ns,
                                       const char *symbol) {
    int i = bracket_index_of(start, ns, symbol);
    if (i >= 0) return end[i];
    int j = bracket_index_of(end, ns, symbol);
    if (j >= 0) return start[j];
    return "";
}

static int quote_add_match(const quotes_cfg *cfg, ll_rule *rule, pending_vec *matches,
                           const quote_loc *loc, const char *const *start,
                           const char *const *end, size_t ns) {
    const char *other = quote_corresponding(start, end, ns, loc->symbol);
    char *msg = format_unpaired_msg(cfg->msgs->unpaired_brackets, other);
    if (!msg) return -1;
    int rc = pending_push(matches, rule, loc->start, loc->start + strlen(loc->symbol), msg,
                          loc->sentence_idx, NULL, 0);
    free(msg);
    return rc;
}

static void quote_remove_inner(quote_vec *opening, int index, const quotes_cfg *cfg, ll_rule *rule,
                               pending_vec *matches, const char *const *start,
                               const char *const *end, size_t ns, int *rc) {
    for (size_t i = opening->n; i > 0; i--) {
        if ((int)(i - 1) <= index) break;
        quote_loc loc = opening->items[i - 1];
        if (*rc == 0 && quote_add_match(cfg, rule, matches, &loc, start, end, ns) != 0) *rc = -1;
        opening->n--;
    }
}

static int unpaired_quotes_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                      ll_sentence *sentences, size_t n_sentences,
                                      ll_rule_match_vec *out) {
    const quotes_cfg *cfg = (const quotes_cfg *)rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    quote_vec opening = {0};
    pending_vec matches = {0};
    const char *last_apostrophe = NULL;
    int was_inch = 0;
    int rc = 0;
    for (size_t si = 0; si < n_sentences && rc == 0; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        for (size_t i = 1; i < nt && rc == 0; i++) {
            const char *token = tokens[i].text ? tokens[i].text : "";
            if (quote_is_opening(cfg, tokens, text, s, nt, i)) {
                const char *symbol = token;
                if (!quote_not_apostrophe(cfg, s, text, i, 0)) {
                    last_apostrophe = symbol;
                    continue;
                }
                if (strcmp(symbol, "\"") == 0) was_inch = 0;
                if (last_apostrophe && strcmp(last_apostrophe, symbol) == 0) last_apostrophe = NULL;
                int index = quote_index_of(&opening, symbol);
                if (index >= 0)
                    quote_remove_inner(&opening, index - 1, cfg, rule, &matches, cfg->start, cfg->end, cfg->n, &rc);
                if (rc == 0 && quote_push(&opening, symbol, tokens[i].start, si) != 0) rc = -1;
            } else if (quote_is_closing(cfg, tokens, text, s, nt, i,
                                        &opening)) {
                const char *symbol = token;
                if (!quote_not_apostrophe(cfg, s, text, i, 0)) {
                    last_apostrophe = symbol;
                    continue;
                }
                int is_inch_symb = strcmp(symbol, "\"") == 0;
                int is_inch = 0;
                if (is_inch_symb) {
                    /* .*\d".* DOTALL */
                    const char *sbeg = text + s->start;
                    size_t slen = s->end - s->start;
                    for (size_t q = 0; q + 1 < slen; q++) {
                        if (sbeg[q] >= '0' && sbeg[q] <= '9' && sbeg[q + 1] == '"') {
                            is_inch = 1;
                            break;
                        }
                    }
                }
                const char *start_symbol = quote_corresponding(cfg->start, cfg->end, cfg->n, symbol);
                int index = quote_index_of(&opening, start_symbol);
                if (index >= 0) {
                    quote_remove_inner(&opening, index, cfg, rule, &matches, cfg->start, cfg->end, cfg->n, &rc);
                    if (rc == 0) {
                        for (size_t q = (size_t)index; q + 1 < opening.n; q++)
                            opening.items[q] = opening.items[q + 1];
                        opening.n--;
                        if (last_apostrophe && strcmp(last_apostrophe, start_symbol) == 0)
                            last_apostrophe = NULL;
                        if (is_inch) was_inch = 1;
                    }
                } else if (quote_not_apostrophe(cfg, s, text, i, 1)) {
                    if (!is_inch && (!is_inch_symb || !was_inch)) {
                        if (!last_apostrophe || strcmp(last_apostrophe, symbol) != 0) {
                            quote_loc loc = {symbol, tokens[i].start, si};
                            if (quote_add_match(cfg, rule, &matches, &loc, cfg->start, cfg->end, cfg->n) != 0)
                                rc = -1;
                        } else {
                            last_apostrophe = NULL;
                        }
                    } else {
                        was_inch = 0;
                    }
                }
            }
        }
    }
    if (rc == 0)
        quote_remove_inner(&opening, -1, cfg, rule, &matches, cfg->start, cfg->end, cfg->n, &rc);
    if (rc == 0) {
        for (size_t i = 0; i < matches.n; i++) {
            ll_rule_match *m = &matches.items[i].m;
            if (ll_native_push_match(out, rule, m->from, m->to, m->message, m->short_message, NULL,
                                     0) != 0) {
                rc = -1;
                break;
            }
        }
    }
    pending_free(&matches);
    free(opening.items);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Word repeat rules (WordRepeatRule and subclasses)                  */
/* ------------------------------------------------------------------ */

typedef enum {
    WR_GENERIC = 0,
    WR_SPANISH,
    WR_ITALIAN,
    WR_ENGLISH,
    WR_PORTUGUESE,
    WR_GERMAN,
    WR_CATALAN
} word_repeat_variant;

typedef struct {
    const extra_msgs *msgs;
    word_repeat_variant variant;
} word_repeat_cfg;

static int str_is_all_digits_or_space(const char *s) {
    if (!s || !*s) return 1;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (!(ll_utf8_is_digit(cp) || ll_utf8_is_space(cp))) return 0;
        p += k;
    }
    return 1;
}

/* Java StringTools.isEmoji */
static int str_is_emoji(const char *s) {
    if (!s) return 0;
    /* Java checks UTF-16 length > 1 and codePointCount != length (i.e. contains
     * a supplementary character), then checks WORD_FOR_SPELLER. */
    int has_supp = 0;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (cp > 0xFFFF) has_supp = 1;
        p += k;
    }
    if (!has_supp) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (!(ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp) || ll_utf8_is_punctuation(cp) ||
              cp == ' ' || cp == 0x00A0))
            return 1;
        p += k;
    }
    return 0;
}

static int wr_is_word(const char *token) {
    if (!token) return 0;
    if (str_is_emoji(token)) return 0;
    if (str_is_all_digits_or_space(token)) return 0;
    if (ll_utf8_len(token) == 1) {
        if (!str_first_is_letter(token)) return 0;
    }
    return 1;
}

static int wr_word_repetition_of(const char *word, const ll_token *tokens, size_t pos) {
    if (pos == 0 || !word) return 0;
    const char *prev = tokens[pos - 1].text ? tokens[pos - 1].text : "";
    const char *cur = tokens[pos].text ? tokens[pos].text : "";
    return strcmp(prev, word) == 0 && strcmp(cur, word) == 0;
}

static int wr_repetition_of_ci(const char *word, const ll_token *tokens, size_t pos) {
    if (pos == 0 || !word) return 0;
    const char *prev = tokens[pos - 1].text ? tokens[pos - 1].text : "";
    const char *cur = tokens[pos].text ? tokens[pos].text : "";
    return strcasecmp(prev, word) == 0 && strcasecmp(cur, word) == 0;
}

static int wr_pos_is_in(const ll_token *tokens, size_t n, long pos, const char *const *tags,
                        size_t ntags) {
    if (pos < 0 || (size_t)pos >= n) return 0;
    for (size_t i = 0; i < ntags; i++)
        if (tok_has_partial_pos(&tokens[pos], tags[i])) return 1;
    return 0;
}

static int wr_regex_full_simple(const char *s, const char *pattern_kind) {
    if (strcmp(pattern_kind, "log") == 0) {
        /* log(ged|s)?|sign(ed|s)? */
        return strcmp(s, "log") == 0 || strcmp(s, "logg") == 0 || strcmp(s, "loged") == 0 ||
               strcmp(s, "logged") == 0 || strcmp(s, "logs") == 0 ||
               strcmp(s, "sign") == 0 || strcmp(s, "signs") == 0 || strcmp(s, "signed") == 0;
    }
    return 0;
}

static int wr_single_char_latin(const char *s) {
    return s && s[0] && !s[1] && ((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z'));
}

static int wr_english_ignore(const ll_token *tokens, size_t n, size_t position) {
    if (position == 0) return 0;
    const char *word = tokens[position].text ? tokens[position].text : "";
    static const char *const vb_tags[] = {"VB", "VBP", "VBZ", "VBG", "VBD", "VBN"};
    static const char *const nn_tags[] = {"NN", "NNS", "NN:U", "NN:UN", "NNP"};
    static const char *const prp_nn[] = {"PRP", "NN"};
    static const char *const that_tags[] = {"MD", "NN", "PRP$", "JJ", "VBZ", "VBD"};
    if ((wr_repetition_of_ci("did", tokens, position) ||
         wr_repetition_of_ci("do", tokens, position) ||
         wr_repetition_of_ci("does", tokens, position)) &&
        position + 1 < n && tokens[position + 1].text &&
        strcasecmp(tokens[position + 1].text, "n't") == 0)
        return 1;
    if (wr_repetition_of_ci("her", tokens, position) &&
        wr_pos_is_in(tokens, n, (long)position - 2, vb_tags, 6) &&
        wr_pos_is_in(tokens, n, (long)position + 1, nn_tags, 5))
        return 1;
    if (wr_repetition_of_ci("had", tokens, position) &&
        wr_pos_is_in(tokens, n, (long)position - 2, prp_nn, 2))
        return 1;
    if (wr_repetition_of_ci("that", tokens, position) &&
        wr_pos_is_in(tokens, n, (long)position + 1, that_tags, 6))
        return 1;
    if (wr_repetition_of_ci("can", tokens, position) &&
        wr_pos_is_in(tokens, n, (long)position - 1, (const char *const[]){"NN"}, 1))
        return 1;
    if (position + 1 < n && tokens[position + 1].text) {
        const char *next = tokens[position + 1].text;
        if ((wr_repetition_of_ci("hip", tokens, position) && strcasecmp(next, "hooray") == 0) ||
            (wr_repetition_of_ci("bam", tokens, position) && strcasecmp(next, "bigelow") == 0) ||
            (wr_repetition_of_ci("wild", tokens, position) && strcasecmp(next, "west") == 0) ||
            (wr_repetition_of_ci("far", tokens, position) && strcasecmp(next, "away") == 0) ||
            (wr_repetition_of_ci("so", tokens, position) && strcasecmp(next, "much") == 0) ||
            (wr_repetition_of_ci("so", tokens, position) && strcasecmp(next, "many") == 0))
            return 1;
    }
    if (wr_repetition_of_ci("s", tokens, position) && position > 1 &&
        tokens[position - 2].text && strlen(tokens[position - 2].text) == 1 &&
        strchr("'’`´‘", tokens[position - 2].text[0]))
        return 1;
    if (wr_repetition_of_ci("in", tokens, position)) {
        if (position > 2 && tokens[position - 3].text &&
            wr_regex_full_simple(tokens[position - 3].text, "log"))
            return 1;
        if (position > 1 && tokens[position - 2].text &&
            wr_regex_full_simple(tokens[position - 2].text, "log"))
            return 1;
    }
    if (wr_repetition_of_ci("a", tokens, position) && position > 1 &&
        tokens[position - 2].text && strcmp(tokens[position - 2].text, ".") == 0)
        return 1;
    if (wr_repetition_of_ci("on", tokens, position) && position > 1 &&
        tokens[position - 2].text && strcmp(tokens[position - 2].text, ".") == 0)
        return 1;
    if (tokens[position - 1].text && strcasecmp(tokens[position - 1].text, word) == 0 &&
        ((position + 1 < n && tokens[position + 1].text &&
          strcasecmp(tokens[position + 1].text, word) == 0) ||
         (position > 1 && tokens[position - 2].text &&
          strcasecmp(tokens[position - 2].text, word) == 0)))
        return 1;
    if (wr_single_char_latin(word) && position > 1 &&
        wr_single_char_latin(tokens[position - 2].text) && position + 1 < n &&
        wr_single_char_latin(tokens[position + 1].text))
        return 1;
    static const char *const repeat_words[] = {
        "aye", "blah", "mau", "uh", "paw", "cha", "yum", "wop", "woop", "fnarr", "fnar",
        "ha", "omg", "boo", "tick", "twinkle", "ta", "la", "x", "hi", "ho", "heh", "jay",
        "walla", "sri", "hey", "hah", "oh", "ouh", "chop", "ring", "beep", "bleep", "yeah",
        "gout", "quack", "meow", "squawk", "whoa", "si", "honk", "brum", "chi", "santorio",
        "lapu", "chow", "shh", "yummy", "boom", "bye", "ah", "aah", "bang", "woof", "wink",
        "yes", "tsk", "hush", "ding", "choo", "miu", "tuk", "yadda", "doo", "sapiens", "tse",
        "no", "Bora"};
    for (size_t i = 0; i < sizeof(repeat_words) / sizeof(repeat_words[0]); i++)
        if (wr_repetition_of_ci(repeat_words[i], tokens, position)) return 1;
    if (wr_repetition_of_ci("wait", tokens, position) && position == 2) return 1;
    size_t wl = strlen(word);
    if (wl >= 2 && strcmp(word + wl - 2, "ay") == 0) {
        const char *prev = tokens[position - 1].text ? tokens[position - 1].text : "";
        if (strcmp(prev, "may") == 0 && strcmp(word, "May") == 0) return 1;
        if (strcmp(prev, "May") == 0 && strcmp(word, "may") == 0) return 1;
        if (n > 2 && tokens[1].text && strcmp(tokens[1].text, "May") == 0 &&
            tokens[2].text && strcmp(tokens[2].text, "May") == 0)
            return 1;
    } else if (wl >= 3 && strcmp(word + wl - 3, "ill") == 0) {
        const char *prev = tokens[position - 1].text ? tokens[position - 1].text : "";
        int r = (strcmp(prev, "will") == 0 && strcmp(word, "Will") == 0) ||
                (strcmp(prev, "Will") == 0 && strcmp(word, "will") == 0) ||
                (n > 2 && tokens[1].text && strcmp(tokens[1].text, "Will") == 0 &&
                 tokens[2].text && strcmp(tokens[2].text, "Will") == 0);
        return r;
    }
    return -1; /* fall through to super.ignore */
}

/* PortugueseWordRepeatRule: "Vulpes vulpes" */
static const char *const PT_TAUTONYMS[] = {
#include "lang/pt/portuguese_tautonyms.inc"
};

static int wr_portuguese_tautonym(const char *genus, const char *species) {
    if (!genus || !species || genus[0] != species[0] - ('a' - 'A') ||
        strcmp(genus + 1, species + 1) != 0)
        return 0;
    size_t lo = 0, hi = sizeof(PT_TAUTONYMS) / sizeof(PT_TAUTONYMS[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int c = strcmp(species, PT_TAUTONYMS[mid]);
        if (c == 0) return 1;
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}

static int wr_portuguese_ignore(const ll_token *tokens, size_t pos) {
    static const char *const reduplicated[] = {"blá", "se", "sapiens", "tuk"};
    static const char *const pronouns[] = {"mas", "a",  "o",   "as",  "os", "na",
                                           "no",  "nas", "nos", "se"};
    for (size_t i = 0; i < sizeof(reduplicated) / sizeof(reduplicated[0]); i++)
        if (wr_word_repetition_of(reduplicated[i], tokens, pos)) return 1;
    if (pos == 0) return 0;
    const char *word = tokens[pos].text ? tokens[pos].text : "";
    if (wr_portuguese_tautonym(tokens[pos - 1].text, word)) return 1;
    /* "Coloquem-na na sala." */
    if (pos > 1 && tokens[pos - 2].text && strcmp(tokens[pos - 2].text, "-") == 0 &&
        !tokens[pos - 1].whitespace_before &&
        str_in(word, pronouns, sizeof(pronouns) / sizeof(pronouns[0])))
        return 1;
    /* "Logo logo"; the Java pattern folds only ASCII letters. */
    return strcasecmp(word, "já") == 0 || strcasecmp(word, "logo") == 0 ||
           strcasecmp(word, "fácil") == 0;
}

/* [a-z], ignoring case */
static int wr_single_ascii_letter(const ll_token *t) {
    return t->text && isalpha((unsigned char)t->text[0]) && !t->text[1];
}

static int wr_german_ignore(const ll_token *tokens, size_t n, size_t pos) {
    const char *prev = tokens[pos - 1].text, *cur = tokens[pos].text;
    if ((pos != 2 && strcmp(prev, "Sie") == 0 && strcmp(cur, "sie") == 0) ||
        (strcmp(prev, "sie") == 0 && strcmp(cur, "Sie") == 0) ||
        (pos != 2 && strcmp(prev, "Waren") == 0 && strcmp(cur, "waren") == 0) ||
        (strcmp(prev, "waren") == 0 && strcmp(cur, "Waren") == 0))
        return 1;
    if (pos > 2 && strcmp(prev, "sie") == 0 && strcmp(cur, "sie") == 0) {
        const ll_token *before = &tokens[pos - 2];
        if (tok_has_pos(before, "KON:UNT")) return 1;
        if (pos + 1 < n &&
            /* "Dann warfen sie sie weg.", "Dann konnte sie sie sehen." */
            ((tok_has_pos_prefix(before, "VER:3:") && tok_has_pos(&tokens[pos + 1], "ZUS")) ||
             (tok_has_pos_prefix(before, "VER:MOD:3") &&
              tok_has_pos(&tokens[pos + 1], "VER:INF:NON"))))
            return 1;
    }
    return pos > 1 && pos + 1 < n && wr_single_ascii_letter(&tokens[pos]) &&
           wr_single_ascii_letter(&tokens[pos - 2]) && wr_single_ascii_letter(&tokens[pos + 1]);
}

static int wr_ignore(const word_repeat_cfg *cfg, const ll_token *tokens, size_t n, size_t pos) {
    if (cfg->variant == WR_SPANISH) {
        if (pos > 0 && (tok_has_pos(&tokens[pos], "_allow_repeat") ||
                        tok_has_pos(&tokens[pos - 1], "_allow_repeat")))
            return 1;
    } else if (cfg->variant == WR_ITALIAN) {
        if (wr_word_repetition_of("così", tokens, pos) ||
            wr_word_repetition_of("passo", tokens, pos) ||
            wr_word_repetition_of("piano", tokens, pos) ||
            wr_word_repetition_of("via", tokens, pos))
            return 1;
    } else if (cfg->variant == WR_ENGLISH) {
        int r = wr_english_ignore(tokens, n, pos);
        if (r >= 0) return r;
    } else if (cfg->variant == WR_PORTUGUESE) {
        if (wr_portuguese_ignore(tokens, pos)) return 1;
    } else if (cfg->variant == WR_GERMAN) {
        if (wr_german_ignore(tokens, n, pos)) return 1;
    } else if (cfg->variant == WR_CATALAN) {
        if (tok_has_pos(&tokens[pos], "_allow_repeat") ||
            tok_has_pos(&tokens[pos - 1], "_allow_repeat") || tok_has_pos(&tokens[pos], "LOC_ADV") ||
            tok_has_lemma(&tokens[pos], "Joan-Lluís Lluís") ||
            tok_has_lemma(&tokens[pos], "Chitty Chitty Bang Bang"))
            return 1;
    }
    static const char *const names[] = {"Phi", "Li", "Xiao", "Duran", "Wagga",
                                        "Abdullah", "Nwe", "Pago", "Cao"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (wr_word_repetition_of(names[i], tokens, pos)) return 1;
    return 0;
}

static int word_repeat_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens,
                             const char *text, ll_rule_match_vec *out) {
    (void)text;
    const word_repeat_cfg *cfg = (const word_repeat_cfg *)rule_data(lang, rule);
    if (!cfg || !tokens) return 0;
    const char *prev_token = "";
    unsigned char *immune = NULL;
    if (cfg->variant == WR_GERMAN) {
        int repeated = 0; /* the antipatterns only matter if there is something to match */
        for (size_t i = 2; i < n_tokens && !repeated; i++)
            repeated = ll_utf8_equal_fold(tokens[i - 1].text, tokens[i].text);
        if (!repeated) return 0;
        immune = ll_german_immunized(lang, LL_DE_AP_WORD_REPEAT, tokens, n_tokens);
    }
    for (size_t i = 1; i < n_tokens; i++) {
        const char *token = tokens[i].text ? tokens[i].text : "";
        if (tokens[i].immunized || (immune && immune[i])) {
            prev_token = "";
            continue;
        }
        if (wr_is_word(token) && prev_token && ll_utf8_equal_fold(prev_token, token) &&
            !wr_ignore(cfg, tokens, n_tokens, i)) {
            const char *sugs[1] = {prev_token};
            if (ll_native_push_match(out, rule, tokens[i - 1].start, tokens[i].end,
                                     cfg->msgs->repetition, cfg->msgs->desc_repetition_short, sugs,
                                     1) != 0) {
                free(immune);
                return -1;
            }
        }
        prev_token = token;
    }
    free(immune);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Word repeat at sentence beginning (WordRepeatBeginningRule)        */
/* ------------------------------------------------------------------ */

typedef enum {
    WRB_GENERIC = 0,
    WRB_SPANISH,
    WRB_ENGLISH,
    WRB_ROMANIAN,
    WRB_PORTUGUESE,
    WRB_GERMAN,
    WRB_CATALAN
} wrb_variant;

typedef struct {
    const extra_msgs *msgs;
    wrb_variant variant;
} wrb_cfg;

static const char *const WRB_BASE_EXCEPTIONS[] = {":", "–", "-", "✔️", "➡️",
                                                  "—", "⭐️", "⚠️"};
static const char *const WRB_ES_ADD[] = {"Adicionalmente", "También", "Asimismo", "Además",
                                         "Igualmente"};
static const char *const WRB_ES_CONTRAST[] = {"Pero", "Empero", "Mas"};
static const char *const WRB_ES_EMPHASIS[] = {"Claramente", "Obviamente", "Definitivamente",
                                              "Absolutamente"};
static const char *const WRB_ES_EXPLAIN[] = {"Específicamente", "Particularmente",
                                             "Concretamente", "Precisamente"};
static const char *const WRB_ES_PRONOUNS[] = {
    "yo", "tú", "él", "ella", "nosostros", "nosotras", "vosotros", "vosotras",
    "ellos", "ellas", "usted", "ustedes"};
static const char *const WRB_ES_EXCEPTIONS_START[] = {
    "el", "la", "los", "las", "punto", "artículo", "módulo", "parte", "sesión",
    "unidad", "tema", "n"};
static const char *const WRB_ES_SENT_EXCEPTIONS[] = {"por un", "por otro", "por otra",
                                                     "por una"};
static const char *const WRB_EN_ADD[] = {"Besides", "Moreover", "Also", "Additionally",
                                         "Furthermore"};
static const char *const WRB_EN_CONTRAST[] = {"Nonetheless", "Alternatively", "Nevertheless"};
static const char *const WRB_EN_EMPHASIS[] = {"Absolutely", "Clearly", "Obviously", "Definitely",
                                              "Indeed", "Importantly", "Undoubtedly"};
static const char *const WRB_EN_EXPLAIN[] = {"Especially", "Specifically", "Particularly"};

static const char *const WRB_PT_ADVERBS[] = {
    "Abaixo", "Acaso", "Acima", "Acolá", "Ademais", "Adentro", "Adiante", "Adicionalmente",
    "Afinal", "Afora", "Agora", "Aí", "Ainda", "Além", "Algures", "Ali", "Aliás", "Amanhã",
    "Amiúde", "Antigamente", "Aonde", "Apenas", "Apesar", "Aquém", "Aqui", "Assaz", "Assim",
    "Até", "Atrás", "Bastante", "Bem", "Bondosamente", "Breve", "Cá", "Casualmente", "Cedo",
    "Certamente", "Certo", "Constantemente", "Cuidadosamente", "Dantes", "Debaixo", "Debalde",
    "Decerto", "Defronte", "Demais", "Demasiado", "Dentro", "Depois", "Depressa", "Detrás",
    "Devagar", "Doravante", "E", "Efetivamente", "Embaixo", "Embora", "Enfim", "Então",
    "Entrementes", "Exclusivamente", "Externamente", "Fora", "Frequentemente", "Generosamente",
    "Hoje", "Imediatamente", "Inclusivamente", "Inda", "Já", "Jamais", "Lá", "Logo", "Longe",
    "Mais", "Mal", "Mas", "Melhor", "Menos", "Mesmo", "Muito", "Não", "Nem", "Nenhures",
    "Nunca", "Onde", "Ontem", "Ora", "Ou", "Outra", "Outro", "Outrora", "Outrossim", "Perto",
    "Pior", "Porventura", "Possivelmente", "Pouco", "Primeiramente", "Primeiro",
    "Principalmente", "Provavelmente", "Provisoriamente", "Quanto", "Quão", "Quase", "Quiçá",
    "Realmente", "Salvo", "Seguidamente", "Sempre", "Senão", "Será", "Sim", "Simplesmente",
    "Só", "Sobremaneira", "Sobremodo", "Sobretudo", "Somente", "Sucessivamente", "Talvez",
    "Também", "Tampouco", "Tanto", "Tão", "Tarde", "Ultimamente", "Unicamente"};

static const char *const WRB_DE_ADVERBS[] = {
    "Auch", "Anschließend", "Außerdem", "Danach", "Ferner", "Nebenher", "Nebenbei", "Überdies",
    "Weiterführend", "Zudem", "Zusätzlich"};

/* In the order of the java.util.HashSet. */
static const char *const WRB_CA_ADD[] = {"Igualment", "Addicionalment", "També"};
static const char *const WRB_CA_CONTRAST[] = {"Però", "Emperò", "Mes"};
static const char *const WRB_CA_CAUSE[] = {"Car", "Perquè"};
static const char *const WRB_CA_EMPHASIS[] = {"Òbviament", "Definitivament", "Clarament",
                                              "Absolutament"};
static const char *const WRB_CA_EXPLAIN[] = {"Precisament", "Particularment", "Específicament",
                                             "Concretament"};
static const char *const WRB_CA_PRONOUNS[] = {
    "jo", "tu", "ell", "ella", "nosaltres", "vosaltres", "ells", "elles", "vostè", "vostès",
    "vosté", "vostés", "vós"};
static const char *const WRB_CA_EXCEPTIONS_START[] = {
    "l'", "el", "la", "els", "les", "punt", "article", "mòdul", "part", "sessió", "unitat",
    "tema", "a", "per", "en", "com"};
static const char *const WRB_CA_PRONOUN_FMT[] = {"A més a més, %s", "Igualment, %s",
                                                 "No sols aixó, sinó que %s"};
#define STR_IN(s, list) str_in(s, list, sizeof(list) / sizeof(list[0]))

static int wrb_is_exception(const wrb_cfg *cfg, const char *token) {
    if (!token) return 0;
    if (str_in(token, WRB_BASE_EXCEPTIONS,
                sizeof(WRB_BASE_EXCEPTIONS) / sizeof(WRB_BASE_EXCEPTIONS[0])))
        return 1;
    if (cfg->variant == WRB_SPANISH || cfg->variant == WRB_CATALAN) {
        uint32_t cp = 0;
        if (token[0] && ll_utf8_decode(token, &cp) > 0 && ll_utf8_is_digit(cp)) return 1;
        char *lower = ll_utf8_tolower(token);
        int r = lower && (cfg->variant == WRB_SPANISH ? STR_IN(lower, WRB_ES_EXCEPTIONS_START)
                                                      : STR_IN(lower, WRB_CA_EXCEPTIONS_START));
        free(lower);
        if (r) return 1;
    } else if (cfg->variant == WRB_ENGLISH) {
        if (strcmp(token, "The") == 0 || strcmp(token, "A") == 0 || strcmp(token, "An") == 0)
            return 1;
    }
    return 0;
}

static int wrb_is_adverb(const wrb_cfg *cfg, const ll_token *tok) {
    const char *token = tok->text ? tok->text : "";
    if (cfg->variant == WRB_SPANISH) {
        if (tok_has_pos(tok, "RG") || tok_has_pos(tok, "LOC_ADV")) return 1;
        return str_in(token, WRB_ES_ADD, 5) || str_in(token, WRB_ES_CONTRAST, 3) ||
               str_in(token, WRB_ES_EMPHASIS, 4) || str_in(token, WRB_ES_EXPLAIN, 4);
    } else if (cfg->variant == WRB_CATALAN) {
        return tok_has_pos(tok, "RG") || tok_has_pos(tok, "LOC_ADV") || STR_IN(token, WRB_CA_ADD) ||
               STR_IN(token, WRB_CA_CONTRAST) || STR_IN(token, WRB_CA_EMPHASIS) ||
               STR_IN(token, WRB_CA_EXPLAIN) || STR_IN(token, WRB_CA_CAUSE);
    } else if (cfg->variant == WRB_ENGLISH) {
        return str_in(token, WRB_EN_ADD, 5) || str_in(token, WRB_EN_CONTRAST, 3) ||
               str_in(token, WRB_EN_EMPHASIS, 7) || str_in(token, WRB_EN_EXPLAIN, 3);
    } else if (cfg->variant == WRB_PORTUGUESE) {
        return str_in(token, WRB_PT_ADVERBS,
                      sizeof(WRB_PT_ADVERBS) / sizeof(WRB_PT_ADVERBS[0]));
    } else if (cfg->variant == WRB_GERMAN) {
        return str_in(token, WRB_DE_ADVERBS, sizeof(WRB_DE_ADVERBS) / sizeof(WRB_DE_ADVERBS[0]));
    } else if (cfg->variant == WRB_ROMANIAN) {
        int is_adv = 0;
        for (size_t i = 0; i < tok->n_readings; i++) {
            const char *p = tok->readings[i].pos;
            if (!p) continue;
            if (p[0] == 'G')
                is_adv = 1;
            else
                return 0;
        }
        return is_adv;
    }
    return 0;
}

static int wrb_sentence_exception(const wrb_cfg *cfg, const char *text, const ll_sentence *s) {
    if (cfg->variant != WRB_SPANISH || !text || !s) return 0;
    size_t len = s->end - s->start;
    char *buf = (char *)malloc(len + 1);
    if (!buf) return 0;
    memcpy(buf, text + s->start, len);
    buf[len] = '\0';
    char *lower = ll_utf8_tolower(buf);
    free(buf);
    if (!lower) return 0;
    int r = 0;
    for (size_t i = 0; i < sizeof(WRB_ES_SENT_EXCEPTIONS) / sizeof(WRB_ES_SENT_EXCEPTIONS[0]); i++) {
        if (strncmp(lower, WRB_ES_SENT_EXCEPTIONS[i], strlen(WRB_ES_SENT_EXCEPTIONS[i])) == 0) {
            r = 1;
            break;
        }
    }
    free(lower);
    return r;
}

static int wrb_push_list_diff(ll_strvec *v, const char *exclude, const char *const *list,
                              size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(list[i], exclude) == 0) continue;
        if (ll_strvec_push(v, list[i]) != 0) return -1;
    }
    return 0;
}

static void wrb_catalan_suggestions(const char *token, ll_strvec *out) {
    char *lower = ll_utf8_tolower(token);
    if (lower && STR_IN(lower, WRB_CA_PRONOUNS)) {
        for (size_t i = 0; i < 3; i++) {
            char buf[64];
            snprintf(buf, sizeof(buf), WRB_CA_PRONOUN_FMT[i], lower);
            ll_strvec_push(out, buf);
        }
    } else if (STR_IN(token, WRB_CA_ADD)) {
        wrb_push_list_diff(out, token, WRB_CA_ADD, 3);
        ll_strvec_push(out, "Així mateix");
        ll_strvec_push(out, "A més a més");
    } else if (STR_IN(token, WRB_CA_CONTRAST)) {
        ll_strvec_push(out, "Així i tot");
        ll_strvec_push(out, "D'altra banda");
        ll_strvec_push(out, "Per altra part");
    } else if (STR_IN(token, WRB_CA_EMPHASIS)) {
        wrb_push_list_diff(out, token, WRB_CA_EMPHASIS, 4);
    } else if (STR_IN(token, WRB_CA_EXPLAIN)) {
        wrb_push_list_diff(out, token, WRB_CA_EXPLAIN, 4);
    } else if (STR_IN(token, WRB_CA_CAUSE)) {
        wrb_push_list_diff(out, token, WRB_CA_CAUSE, 2);
        ll_strvec_push(out, "Ja que");
        ll_strvec_push(out, "Per tal com");
        ll_strvec_push(out, "Pel fet que");
        ll_strvec_push(out, "Puix que");
    }
    free(lower);
}

static int wrb_suggestions(const wrb_cfg *cfg, const ll_token *tok, ll_strvec *out) {
    const char *token = tok->text ? tok->text : "";
    if (cfg->variant == WRB_CATALAN) wrb_catalan_suggestions(token, out);
    if (cfg->variant == WRB_SPANISH) {
        char *lower = ll_utf8_tolower(token);
        if (lower && str_in(lower, WRB_ES_PRONOUNS,
                            sizeof(WRB_ES_PRONOUNS) / sizeof(WRB_ES_PRONOUNS[0]))) {
            char *s1 = NULL, *s2 = NULL, *s3 = NULL;
            size_t l = strlen(lower);
            s1 = (char *)malloc(l + 16);
            s2 = (char *)malloc(l + 19);
            s3 = (char *)malloc(l + 32);
            if (s1) snprintf(s1, l + 16, "Además, %s", lower);
            if (s2) snprintf(s2, l + 19, "Igualmente, %s", lower);
            if (s3) snprintf(s3, l + 32, "No solo eso, sino que %s", lower);
            if (s1) ll_strvec_push(out, s1);
            if (s2) ll_strvec_push(out, s2);
            if (s3) ll_strvec_push(out, s3);
            free(s1); free(s2); free(s3);
        }
        free(lower);
        if (str_in(token, WRB_ES_ADD, 5)) {
            wrb_push_list_diff(out, token, WRB_ES_ADD, 5);
            ll_strvec_push(out, "Así mismo");
        } else if (str_in(token, WRB_ES_CONTRAST, 3)) {
            ll_strvec_push(out, "Aun así");
            ll_strvec_push(out, "Por otra parte");
            ll_strvec_push(out, "Sin embargo");
        } else if (str_in(token, WRB_ES_EMPHASIS, 4)) {
            wrb_push_list_diff(out, token, WRB_ES_EMPHASIS, 4);
        } else if (str_in(token, WRB_ES_EXPLAIN, 4)) {
            wrb_push_list_diff(out, token, WRB_ES_EXPLAIN, 4);
        }
        return 0;
    }
    if (cfg->variant == WRB_ENGLISH) {
        if (tok_has_pos(tok, "PRP")) {
            const char *adapted = token;
            char *lower = NULL;
            if (strcmp(token, "I") != 0) {
                lower = ll_utf8_tolower(token);
                adapted = lower ? lower : token;
            }
            size_t l = strlen(adapted);
            char *s1 = (char *)malloc(l + 17);
            char *s2 = (char *)malloc(l + 13);
            char *s3 = (char *)malloc(l + 25);
            if (s1) snprintf(s1, l + 17, "Furthermore, %s", adapted);
            if (s2) snprintf(s2, l + 13, "Likewise, %s", adapted);
            if (s3) snprintf(s3, l + 25, "Not only that, but %s", adapted);
            if (s1) ll_strvec_push(out, s1);
            if (s2) ll_strvec_push(out, s2);
            if (s3) ll_strvec_push(out, s3);
            free(s1); free(s2); free(s3);
            free(lower);
        } else if (str_in(token, WRB_EN_ADD, 5)) {
            wrb_push_list_diff(out, token, WRB_EN_ADD, 5);
            ll_strvec_push(out, "In addition");
            ll_strvec_push(out, "As well as");
        } else if (str_in(token, WRB_EN_CONTRAST, 3)) {
            wrb_push_list_diff(out, token, WRB_EN_CONTRAST, 3);
            ll_strvec_push(out, "Even so");
            ll_strvec_push(out, "On the other hand");
        } else if (str_in(token, WRB_EN_EMPHASIS, 7)) {
            wrb_push_list_diff(out, token, WRB_EN_EMPHASIS, 7);
        } else if (str_in(token, WRB_EN_EXPLAIN, 3)) {
            wrb_push_list_diff(out, token, WRB_EN_EXPLAIN, 3);
        }
    }
    return 0;
}

static int wrb_sentence_ends_like_sentence(const char *text, const ll_sentence *s) {
    if (!text || !s) return 0;
    size_t a = s->start, b = s->end;
    while (a < b) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + a, &cp);
        if (k == 0 || !is_ws_cp2(cp)) break;
        a += k;
    }
    while (b > a) {
        size_t p = b - 1;
        while (p > a && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0 || p + k != b) break;
        if (!is_ws_cp2(cp)) break;
        b = p;
    }
    /* trim().matches(".+[.?!]$"): Java regex '.' does not match line
     * terminators, so any internal newline makes the match fail. */
    size_t len = b - a;
    if (len < 2) return 0;
    for (size_t p = a; p < b; p++)
        if (text[p] == '\n' || text[p] == '\r') return 0;
    char last = text[b - 1];
    return last == '.' || last == '?' || last == '!';
}

static int wrb_text_match(ll_language *lang, ll_rule *rule, const char *text,
                          ll_sentence *sentences, size_t n_sentences, ll_rule_match_vec *out) {
    const wrb_cfg *cfg = (const wrb_cfg *)rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    char *last_token = strdup("");
    char *before_last = strdup("");
    if (!last_token || !before_last) {
        free(last_token);
        free(before_last);
        return -1;
    }
    int prev_sentence_valid = 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        if (wrb_sentence_exception(cfg, text, s)) {
            prev_sentence_valid = 0;
            continue;
        }
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        char *token = strdup("");
        if (!token) {
            free(last_token);
            free(before_last);
            return -1;
        }
        if (nt > 1) {
            free(token);
            token = strdup(tokens[1].text ? tokens[1].text : "");
            if (nt > 3) {
                int is_word = 1;
                if (ll_utf8_len(token) == 1 && !str_first_is_letter(token)) is_word = 0;
                if (is_word && strcmp(last_token, token) == 0 &&
                    !wrb_is_exception(cfg, token) &&
                    !wrb_is_exception(cfg, tokens[2].text ? tokens[2].text : "") &&
                    !wrb_is_exception(cfg, tokens[3].text ? tokens[3].text : "") &&
                    prev_sentence_valid && wrb_sentence_ends_like_sentence(text, &sentences[si - 1])) {
                    const char *short_msg = NULL;
                    if (wrb_is_adverb(cfg, &tokens[1]))
                        short_msg = cfg->msgs->rep_begin_adv;
                    else if (strcmp(before_last, token) == 0)
                        short_msg = cfg->msgs->rep_begin_word;
                    else
                        short_msg = "";
                    if (short_msg && *short_msg) {
                        size_t ml = strlen(short_msg) + strlen(cfg->msgs->rep_begin_thes) + 2;
                        char *msg = (char *)malloc(ml);
                        if (!msg) {
                            free(token);
                            free(last_token);
                            free(before_last);
                            return -1;
                        }
                        snprintf(msg, ml, "%s %s", short_msg, cfg->msgs->rep_begin_thes);
                        ll_strvec sugs = {0};
                        wrb_suggestions(cfg, &tokens[1], &sugs);
                        const char **sptr = NULL;
                        if (sugs.n > 0) {
                            sptr = (const char **)malloc(sugs.n * sizeof(char *));
                            if (sptr) {
                                for (size_t k = 0; k < sugs.n; k++) sptr[k] = sugs.items[k];
                            }
                        }
                        int rc = ll_native_push_match(out, rule, tokens[1].start, tokens[1].end,
                                                      msg, short_msg, sptr,
                                                      sptr ? sugs.n : 0);
                        free(sptr);
                        ll_strvec_free(&sugs);
                        free(msg);
                        if (rc != 0) {
                            free(token);
                            free(last_token);
                            free(before_last);
                            return -1;
                        }
                    }
                }
            }
        }
        free(before_last);
        before_last = last_token;
        last_token = token;
        prev_sentence_valid = 1;
    }
    free(last_token);
    free(before_last);
    return 0;
}

/* ------------------------------------------------------------------ */
/* ES_QUESTION_MARK (QuestionMarkRule)                                */
/* ------------------------------------------------------------------ */

static int qm_has_token_at_pos(const char *ch, const ll_sentence *s, const char *text,
                               const ll_token *tokens, size_t nt) {
    size_t i = nt - 1;
    while (i > 0) {
        const char *t = tokens[i].text ? tokens[i].text : "";
        if (strcmp(t, ch) == 0) {
            int ignore = 0;
            if (i < nt - 1 && tokens[i + 1].text) {
                int next_ws_before = tok_ws_before(s, text, tokens, i + 1);
                if (!next_ws_before && !ll_native_is_punctuation_mark(tokens[i + 1].text))
                    ignore = 1;
            }
            if (!ignore) return (int)i;
        }
        i--;
    }
    return -1;
}

static int question_mark_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                    ll_sentence *sentences, size_t n_sentences,
                                    ll_rule_match_vec *out) {
    (void)lang;
    (void)rule;
    if (!sentences) return 0;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        if (nt < 1) continue;
        int needs_q = qm_has_token_at_pos("?", s, text, tokens, nt);
        int needs_e = qm_has_token_at_pos("!", s, text, tokens, nt);
        if (!(needs_q > 1 || needs_e > 1)) continue;
        int has_inv_q = 0, has_inv_e = 0;
        int first_token = -1;
        for (size_t i = 0; i < nt; i++) {
            const char *tok = tokens[i].text ? tokens[i].text : "";
            if (first_token < 0 && !tok_is_sent_start(&tokens[i]) &&
                !ll_native_is_punctuation_mark(tok))
                first_token = (int)i;
            if (strcmp(tok, "¿") == 0 && (int)i < needs_q)
                has_inv_q = 1;
            else if (strcmp(tok, "¡") == 0 && (int)i < needs_e)
                has_inv_e = 1;
            if (!tok_is_sentence_end(&tokens[i]) &&
                ((strcmp(tok, "?") == 0 && (int)i > needs_q) ||
                 (strcmp(tok, "!") == 0 && (int)i > needs_e)))
                first_token = -1;
            if (i > 2 && i + 2 < nt) {
                const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
                const char *t2 = tokens[i + 1].text ? tokens[i + 1].text : "";
                const char *t3 = tokens[i + 2].text ? tokens[i + 2].text : "";
                int pt_dt_next = tok_has_pos_prefix(&tokens[i + 1], "PT") ||
                                 tok_has_pos_prefix(&tokens[i + 1], "DT");
                int pt_dt_next2 = tok_has_pos_prefix(&tokens[i + 2], "PT") ||
                                  tok_has_pos_prefix(&tokens[i + 2], "DT");
                if (strcmp(prev, ",") == 0 && tok_has_pos(&tokens[i], "CC") &&
                    tok_has_pos(&tokens[i + 1], "SPS00") && pt_dt_next2)
                    first_token = (int)i;
                if (strcmp(prev, ",") == 0 && tok_has_pos(&tokens[i], "SPS00") && pt_dt_next)
                    first_token = (int)i;
                if (strcmp(prev, ",") == 0 && tok_has_pos(&tokens[i], "CC") && pt_dt_next)
                    first_token = (int)i;
                if (strcmp(prev, ",") == 0 &&
                    (tok_has_pos_prefix(&tokens[i], "PT") || tok_has_pos_prefix(&tokens[i], "DT")))
                    first_token = (int)i;
                if (strcmp(prev, ",") == 0 && tok_has_pos(&tokens[i], "CC") &&
                    (strcmp(t2, "no") == 0 || strcmp(t2, "sí") == 0))
                    first_token = (int)i;
                (void)t3;
            }
            if (i > 2 && i < nt) {
                const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
                if (strcmp(prev, ",") == 0 &&
                    (strcmp(tok, "no") == 0 || strcmp(tok, "sí") == 0 || strcmp(tok, "eh") == 0))
                    first_token = (int)i;
            }
        }
        if (first_token >= 0 && !tok_has_pos(&tokens[first_token], "_english_ignore_")) {
            const char *sym = NULL;
            if (needs_q > 1 && needs_e > 1) {
                /* ignore */
            } else if (needs_q > 1 && !has_inv_q) {
                sym = "¿";
            } else if (needs_e > 1 && !has_inv_e) {
                sym = "¡";
            }
            if (sym) {
                const char *ft = tokens[first_token].text ? tokens[first_token].text : "";
                size_t ml = strlen(sym) + strlen(ft) + 64;
                char *msg = (char *)malloc(ml);
                char *sug = (char *)malloc(strlen(sym) + strlen(ft) + 1);
                if (!msg || !sug) {
                    free(msg);
                    free(sug);
                    return -1;
                }
                snprintf(msg, ml, "Símbolo desparejado: Parece que falta un '%s'", sym);
                strcpy(sug, sym);
                strcat(sug, ft);
                const char *sugs[1] = {sug};
                int rc = ll_native_push_match(out, rule, tokens[first_token].start,
                                              tokens[first_token].end, msg, "", sugs, 1);
                free(msg);
                free(sug);
                if (rc != 0) return -1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* WHITESPACE_PUNCTUATION (WhitespaceBeforePunctuationRule)           */
/* ------------------------------------------------------------------ */

/* Count whitespace codepoints between a and b; returns count and sets *first_last
 * to the start of the last whitespace codepoint (or a if none). */
static int count_ws_between(const char *text, size_t a, size_t b, size_t *last_ws_start) {
    int count = 0;
    size_t last = a;
    size_t p = a;
    while (p < b) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0 || p + k > b) break;
        if (is_ws_cp2(cp)) {
            count++;
            last = p;
        } else {
            count = 0;
            last = a;
        }
        p += k;
    }
    if (last_ws_start) *last_ws_start = last;
    return count;
}

static int ws_punct_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                          const char *text, ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !tokens || nt < 2 || !text) return 0;
    for (size_t i = 1; i < nt; i++) {
        const char *tok = tokens[i].text ? tokens[i].text : "";
        size_t prev_end = tokens[i - 1].end;
        size_t last_ws_start = prev_end;
        int ws_count = count_ws_between(text, prev_end, tokens[i].start, &last_ws_start);
        if (ws_count <= 0) continue;
        const char *msg = NULL;
        const char *sug = NULL;
        if (strcmp(tok, ":") == 0) {
            msg = m->no_space_before_colon;
            sug = ":";
            /* exception case for figures such as " : 0": tokens[i+1] whitespace
             * and tokens[i+2] starts with a digit. Each whitespace char is a
             * separate token, so this only applies for exactly one whitespace
             * character after the colon. */
            if (i + 1 < nt && tokens[i + 1].text) {
                size_t next_ws_last = 0;
                int after_ws = count_ws_between(text, tokens[i].end, tokens[i + 1].start,
                                                &next_ws_last);
                if (after_ws == 1) {
                    uint32_t cp = 0;
                    ll_utf8_decode(tokens[i + 1].text, &cp);
                    if (ll_utf8_is_digit(cp)) msg = NULL;
                }
            }
        } else if (strcmp(tok, ";") == 0) {
            msg = m->no_space_before_semicolon;
            sug = ";";
        } else if (i > 1 && strcmp(tok, "%") == 0) {
            /* tokens[i-2] in LT's token list: only a number if exactly one
             * whitespace token precedes '%'. */
            if (ws_count == 1) {
                const char *prev = tokens[i - 1].text ? tokens[i - 1].text : "";
                uint32_t cp = 0;
                if (prev[0] && ll_utf8_decode(prev, &cp) > 0 && ll_utf8_is_digit(cp)) {
                    msg = m->no_space_before_percentage;
                    sug = "%";
                }
            }
        }
        if (msg) {
            size_t from = last_ws_start;
            size_t to = tokens[i].end;
            const char *sugs[1] = {sug};
            if (ll_native_push_match(out, rule, from, to, msg, "", sugs, 1) != 0) return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Paragraph helpers and readability rules                            */
/* ------------------------------------------------------------------ */

static int paragraph_ends_with(const char *text, const ll_sentence *s, const char *suffix) {
    size_t sl = strlen(suffix);
    if (!text || s->end < s->start || s->end - s->start < sl) return 0;
    return memcmp(text + s->end - sl, suffix, sl) == 0;
}

static int paragraph_starts_with(const char *text, const ll_sentence *s, const char *prefix) {
    size_t pl = strlen(prefix);
    if (!text || s->end < s->start || s->end - s->start < pl) return 0;
    return memcmp(text + s->start, prefix, pl) == 0;
}

/* Tools.isParagraphEnd(sentences, n, lang); singleLineBreaksMarksPara is
 * false for the SRX tokenizers of gl/en/es. */
static int extra_is_paragraph_end(const char *text, ll_sentence *sentences, size_t n_sentences,
                                  size_t idx) {
    if (idx >= n_sentences - 1) return 1;
    const ll_sentence *s = &sentences[idx];
    if (paragraph_ends_with(text, s, "\n\n") || paragraph_ends_with(text, s, "\n\r\n\r") ||
        paragraph_ends_with(text, s, "\r\n\r\n"))
        return 1;
    const ll_sentence *next = &sentences[idx + 1];
    if (paragraph_starts_with(text, next, "\n") || paragraph_starts_with(text, next, "\r\n"))
        return 1;
    return 0;
}

typedef struct {
    const extra_msgs *msgs;
    int max_words;
} long_sentence_cfg;

typedef struct {
    const extra_msgs *msgs;
    int max_words;
} long_paragraph_cfg;

static char *format_int_msg(const char *pattern, int n) {
    char *out = (char *)malloc(strlen(pattern) + 32);
    if (!out) return NULL;
    char num[32];
    snprintf(num, sizeof(num), "%d", n);
    const char *pos = strstr(pattern, "{0}");
    if (!pos) {
        strcpy(out, pattern);
        return out;
    }
    size_t pre = (size_t)(pos - pattern);
    memcpy(out, pattern, pre);
    strcpy(out + pre, num);
    strcat(out + pre, pos + 3);
    return out;
}

static int has_quoted_sentence_end(const char *text, const ll_sentence *s) {
    if (!text || s->end <= s->start) return 0;
    const char *p = text + s->start;
    size_t len = s->end - s->start;
    for (size_t i = 0; i + 1 < len; i++) {
        char c = p[i];
        if (c != '?' && c != '!' && c != '.') continue;
        size_t k = 1;
        uint32_t cp = 0;
        size_t kl = ll_utf8_decode(p + i + 1, &cp);
        if (kl == 0) break;
        (void)k;
        if (cp == '"' || cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0x00BB ||
            cp == 0x00AB)
            return 1;
        (void)kl;
    }
    return 0;
}

/* Index in LongSentenceRule's OPENING_QUOTES / CLOSING_QUOTES lists (-1 if
 * absent). */
static int long_sentence_quote_index(const char *tok, int opening) {
    static const char *const open[] = {"\"", "“", "„", "«", "(", "[", "{", "—"};
    static const char *const close[] = {"\"", "”", "“", "»", ")", "]", "}", "—"};
    const char *const *list = opening ? open : close;
    size_t n = opening ? sizeof(open) / sizeof(open[0]) : sizeof(close) / sizeof(close[0]);
    for (size_t i = 0; i < n; i++)
        if (list[i] && strcmp(tok, list[i]) == 0) return (int)i;
    return -1;
}

static int long_sentence_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                    ll_sentence *sentences, size_t n_sentences,
                                    ll_rule_match_vec *out) {
    const long_sentence_cfg *cfg = (const long_sentence_cfg *)rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    char *msg = format_int_msg(cfg->msgs->long_sentence_msg, cfg->max_words);
    if (!msg) return -1;
    for (size_t si = 0; si < n_sentences; si++) {
        ll_sentence *s = &sentences[si];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        /* Java checks tokens.length (with whitespace tokens) < maxWords. Since
         * tokens.length >= 2*nt, approximate by checking the sentence text. */
        if ((int)nt < cfg->max_words) continue;
        if (has_quoted_sentence_end(text, s)) continue;
        size_t i = 0;
        int index_of_quote = -1;
        ll_token *from_tok = NULL; /* first word of the sentence, also for later parts */
        while (i < nt) {
            int num_words = 0;
            while (i < nt) {
                const char *tok = tokens[i].text ? tokens[i].text : "";
                if (strcmp(tok, ":") == 0 || strcmp(tok, ";") == 0) break;
                /* A line break starts a new part. */
                if (i > 0 && text && tokens[i - 1].end < tokens[i].start &&
                    memchr(text + tokens[i - 1].end, '\n', tokens[i].start - tokens[i - 1].end))
                    num_words = 0;
                int opening = long_sentence_quote_index(tok, 1);
                int closing = long_sentence_quote_index(tok, 0);
                if (index_of_quote == -1 && opening >= 0) {
                    index_of_quote = opening;
                } else if (index_of_quote > -1 && closing == index_of_quote) {
                    index_of_quote = -1;
                }
                int is_word = str_first_is_letter(tok);
                if (is_word && index_of_quote == -1) {
                    if (!from_tok) from_tok = &tokens[i];
                    if (num_words == cfg->max_words) {
                        ll_token *to_tok = NULL;
                        for (size_t j = nt; j > 0; j--) {
                            const char *jt = tokens[j - 1].text ? tokens[j - 1].text : "";
                            if (str_first_is_letter(jt)) {
                                if (j < nt && tokens[j].text &&
                                    (strcmp(tokens[j].text, ".") == 0 ||
                                     strcmp(tokens[j].text, "?") == 0 ||
                                     strcmp(tokens[j].text, "!") == 0))
                                    to_tok = &tokens[j];
                                else
                                    to_tok = &tokens[j - 1];
                                break;
                            }
                        }
                        size_t from = from_tok ? from_tok->start : tokens[0].start;
                        size_t to = to_tok ? to_tok->end : tokens[nt - 1].end;
                        if (ll_native_push_match(out, rule, from, to, msg, "", NULL, 0) != 0) {
                            free(msg);
                            return -1;
                        }
                        break;
                    }
                    num_words++;
                }
                i++;
            }
            i++;
        }
    }
    free(msg);
    return 0;
}

static int tok_is_nonword(const ll_token *t) {
    return t && str_is_nonword_token(t->text ? t->text : "");
}

static int long_paragraph_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                     ll_sentence *sentences, size_t n_sentences,
                                     ll_rule_match_vec *out) {
    const long_paragraph_cfg *cfg = (const long_paragraph_cfg *)rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    char *msg = format_int_msg(cfg->msgs->long_paragraph_msg, cfg->max_words);
    if (!msg) return -1;
    int word_count = 0;
    size_t start_pos = 0, end_pos = 0;
    int para_has_linebreaks = 0;
    for (size_t n = 0; n < n_sentences; n++) {
        ll_sentence *s = &sentences[n];
        int para_end = extra_is_paragraph_end(text, sentences, n_sentences, n);
        if (!para_end && text) {
            /* sentence text with leading \n+ removed contains \n */
            size_t p = s->start;
            while (p < s->end && text[p] == '\n') p++;
            for (; p < s->end; p++)
                if (text[p] == '\n') {
                    para_has_linebreaks = 1;
                    break;
                }
        }
        for (size_t ti = 0; ti < s->n_tokens; ti++) {
            ll_token *tok = &s->tokens[ti];
            if (!tok_is_sent_start(tok) && !tok_is_nonword(tok)) {
                word_count++;
                if (word_count == cfg->max_words) {
                    end_pos = tok->end;
                } else if (word_count == cfg->max_words - 1) {
                    start_pos = tok->start;
                }
            }
        }
        if (para_end) {
            if (word_count > cfg->max_words + 5 && !para_has_linebreaks) {
                if (ll_native_push_match(out, rule, start_pos, end_pos, msg, "", NULL, 0) != 0) {
                    free(msg);
                    return -1;
                }
            }
            word_count = 0;
            para_has_linebreaks = 0;
        }
    }
    if (word_count > cfg->max_words) {
        if (ll_native_push_match(out, rule, start_pos, end_pos, msg, "", NULL, 0) != 0) {
            free(msg);
            return -1;
        }
    }
    free(msg);
    return 0;
}

static int is_newline_cp(uint32_t cp) {
    return cp == '\n' || cp == '\r';
}

static int is_del_ws_cp(uint32_t cp) {
    return is_ws_cp2(cp) && !is_newline_cp(cp) && cp != 0x200B;
}

/* Returns the start of the last codepoint ending at pos (>= min_pos). */
static size_t cp_start_before(const char *text, size_t pos, size_t min_pos) {
    if (pos <= min_pos) return min_pos;
    size_t p = pos - 1;
    while (p > min_pos && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
    return p;
}

static int text_has_newline(const char *text, size_t a, size_t b, int *starts_nl, int *count) {
    int n = 0, first = 1, starts = 0;
    size_t p = a;
    while (p < b) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0 || p + k > b) break;
        int nl = is_newline_cp(cp);
        if (first) {
            starts = nl;
            first = 0;
        }
        if (nl) n++;
        p += k;
    }
    if (starts_nl) *starts_nl = starts;
    if (count) *count = n;
    return n > 0;
}

/* Emulates WhiteSpaceBeforeParagraphEnd using our sentence segmentation,
 * which omits LT's whitespace-only sentences between paragraphs. */
static int whitespace_paragraph_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                           ll_sentence *sentences, size_t n_sentences,
                                           ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !sentences || !text) return 0;
    for (size_t n = 0; n < n_sentences; n++) {
        ll_sentence *s = &sentences[n];
        /* Does the sentence text itself end with linebreaks? */
        size_t lb_pos = s->end;
        int trailing_nl_count = 0;
        while (lb_pos > s->start) {
            size_t p = cp_start_before(text, lb_pos, s->start);
            uint32_t cp = 0;
            ll_utf8_decode(text + p, &cp);
            if (!is_newline_cp(cp)) break;
            lb_pos = p;
            trailing_nl_count++;
        }
        size_t gap_start = s->end;
        size_t gap_end = (n + 1 < n_sentences) ? sentences[n + 1].start : s->end;
        int gap_starts_nl = 0, gap_nl_count = 0;
        int gap_has_nl = 0;
        if (gap_end > gap_start)
            gap_has_nl = text_has_newline(text, gap_start, gap_end, &gap_starts_nl,
                                          &gap_nl_count);
        int is_last = (n + 1 >= n_sentences);
        int para_end = 0;
        if (is_last) {
            para_end = 1;
        } else if (trailing_nl_count >= 2) {
            para_end = 1;
        } else if (gap_has_nl && gap_starts_nl) {
            para_end = 1;
        } else if (gap_nl_count >= 2) {
            para_end = 1;
        } else if (trailing_nl_count == 1) {
            /* single trailing newline: LT checks next sentence starts with 
 */
            int next_starts_nl = 0, next_nl = 0;
            text_has_newline(text, sentences[n + 1].start, sentences[n + 1].end,
                             &next_starts_nl, &next_nl);
            if (next_starts_nl) para_end = 1;
        }
        if (!para_end) continue;

        if (trailing_nl_count > 0) {
            /* Trailing linebreak run inside the sentence. LT's lb stops at the
             * last non-linebreak token, which ends at lb_pos. */
            size_t lw = lb_pos;
            while (lw > s->start) {
                size_t p = cp_start_before(text, lw, s->start);
                uint32_t cp = 0;
                ll_utf8_decode(text + p, &cp);
                if (!is_del_ws_cp(cp)) break;
                lw = p;
            }
            if (lw < lb_pos) {
                size_t from = lw;
                const char *sug = "";
                char *sugbuf = NULL;
                if (lw > s->start) {
                    size_t tok_start = lw;
                    for (size_t ti = 0; ti < s->n_tokens; ti++) {
                        ll_token *tok = &s->tokens[ti];
                        if (tok->end == lw) {
                            tok_start = tok->start;
                            sug = tok->text ? tok->text : "";
                            break;
                        }
                    }
                    if (!sug[0]) {
                        size_t q = lw;
                        while (q > s->start) {
                            size_t p = cp_start_before(text, q, s->start);
                            uint32_t cp = 0;
                            ll_utf8_decode(text + p, &cp);
                            if (is_ws_cp2(cp)) break;
                            q = p;
                        }
                        tok_start = q;
                        sugbuf = strndup(text + tok_start, lw - tok_start);
                        sug = sugbuf ? sugbuf : "";
                    }
                    from = tok_start;
                }
                const char *sugs[1] = {sug};
                int rc = ll_native_push_match(out, rule, from, lb_pos, m->ws_para_msg, "",
                                              sugs, 1);
                free(sugbuf);
                if (rc != 0) return -1;
            }
            continue;
        }

        if (gap_has_nl && gap_starts_nl) {
            /* Paragraph break at the start of the gap: LT keeps the trailing
             * whitespace with the previous sentence. */
            size_t lw = s->end;
            while (lw > s->start) {
                size_t p = cp_start_before(text, lw, s->start);
                uint32_t cp = 0;
                ll_utf8_decode(text + p, &cp);
                if (!is_del_ws_cp(cp)) break;
                lw = p;
            }
            if (lw < s->end) {
                size_t from = lw;
                const char *sug = "";
                char *sugbuf = NULL;
                if (lw > s->start) {
                    size_t tok_start = lw;
                    for (size_t ti = 0; ti < s->n_tokens; ti++) {
                        ll_token *tok = &s->tokens[ti];
                        if (tok->end == lw) {
                            tok_start = tok->start;
                            sug = tok->text ? tok->text : "";
                            break;
                        }
                    }
                    if (!sug[0]) {
                        size_t q = lw;
                        while (q > s->start) {
                            size_t p = cp_start_before(text, q, s->start);
                            uint32_t cp = 0;
                            ll_utf8_decode(text + p, &cp);
                            if (is_ws_cp2(cp)) break;
                            q = p;
                        }
                        tok_start = q;
                        sugbuf = strndup(text + tok_start, lw - tok_start);
                        sug = sugbuf ? sugbuf : "";
                    }
                    from = tok_start;
                }
                const char *sugs[1] = {sug};
                int rc = ll_native_push_match(out, rule, from, s->end, m->ws_para_msg, "", sugs,
                                              1);
                free(sugbuf);
                if (rc != 0) return -1;
            }
            continue;
        }

        if (gap_has_nl && gap_nl_count >= 2) {
            /* Gap starts with whitespace before the linebreaks: LT treats the
             * gap as a whitespace-only sentence and matches its leading
             * whitespace with an empty suggestion. */
            size_t nl = gap_end;
            while (nl > gap_start) {
                size_t p = cp_start_before(text, nl, gap_start);
                uint32_t cp = 0;
                ll_utf8_decode(text + p, &cp);
                if (!is_newline_cp(cp)) break;
                nl = p;
            }
            if (nl > gap_start) {
                const char *sugs[1] = {""};
                if (ll_native_push_match(out, rule, gap_start, nl, m->ws_para_msg, "", sugs,
                                         1) != 0)
                    return -1;
            }
            continue;
        }

        if (is_last) {
            /* Last sentence always ends a paragraph: trailing whitespace at
             * end of text is reported like LT. */
            size_t lw = s->end;
            while (lw > s->start) {
                size_t p = cp_start_before(text, lw, s->start);
                uint32_t cp = 0;
                ll_utf8_decode(text + p, &cp);
                if (!is_del_ws_cp(cp)) break;
                lw = p;
            }
            if (lw < s->end) {
                size_t from = lw;
                const char *sug = "";
                char *sugbuf = NULL;
                if (lw > s->start) {
                    size_t tok_start = lw;
                    for (size_t ti = 0; ti < s->n_tokens; ti++) {
                        ll_token *tok = &s->tokens[ti];
                        if (tok->end == lw) {
                            tok_start = tok->start;
                            sug = tok->text ? tok->text : "";
                            break;
                        }
                    }
                    if (!sug[0]) {
                        size_t q = lw;
                        while (q > s->start) {
                            size_t p = cp_start_before(text, q, s->start);
                            uint32_t cp = 0;
                            ll_utf8_decode(text + p, &cp);
                            if (is_ws_cp2(cp)) break;
                            q = p;
                        }
                        tok_start = q;
                        sugbuf = strndup(text + tok_start, lw - tok_start);
                        sug = sugbuf ? sugbuf : "";
                    }
                    from = tok_start;
                }
                const char *sugs[1] = {sug};
                int rc = ll_native_push_match(out, rule, from, s->end, m->ws_para_msg, "",
                                              sugs, 1);
                free(sugbuf);
                if (rc != 0) return -1;
            }
        }
    }
    return 0;
}

static int whitespace_paragraph_begin_match(ll_language *lang, ll_rule *rule, ll_token *tokens,
                                            size_t nt, const char *text,
                                            ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !tokens || nt < 2 || !text) return 0;
    /* Rule: for i=1; tokens[i] is deletable whitespace; i++; if i>1 &&
     * !tokens[i].isLinebreak(): match tokens[1].start..tokens[i].end with
     * suggestion tokens[i].token. Our tokens exclude whitespace; look at the
     * gap before tokens[1]. */
    size_t start = tokens[0].end;
    size_t p = start;
    while (p < tokens[1].start) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + p, &cp);
        if (k == 0) break;
        if (!(is_ws_cp2(cp) && cp != 0x200B && cp != '\n' && cp != '\r')) break;
        p += k;
    }
    if (p > start) {
        const char *sug = tokens[1].text ? tokens[1].text : "";
        const char *sugs[1] = {sug};
        /* The rule matches from the first whitespace token to the end of the
         * first non-whitespace token. */
        if (ll_native_push_match(out, rule, start, tokens[1].end, m->ws_para_begin_msg, "", sugs,
                                 1) != 0)
            return -1;
    }
    return 0;
}

static int empty_line_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                 ll_sentence *sentences, size_t n_sentences,
                                 ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !sentences) return 0;
    for (size_t n = 0; n + 1 < n_sentences; n++) {
        if (!extra_is_paragraph_end(text, sentences, n_sentences, n)) continue;
        ll_sentence *s = &sentences[n];
        int second_mark = paragraph_ends_with(text, s, "\n\n") ||
                          paragraph_ends_with(text, s, "\n\r\n\r") ||
                          paragraph_ends_with(text, s, "\r\n\r\n");
        if (!second_mark) continue;
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        if (nt > 1) {
            ll_token *last = &tokens[nt - 1];
            if (ll_native_push_match(out, rule, last->start, last->end, m->empty_line_msg, "",
                                     NULL, 0) != 0)
                return -1;
        }
    }
    return 0;
}

static int para_repeat_match(ll_language *lang, ll_rule *rule, const char *text,
                             ll_sentence *sentences, size_t n_sentences, ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !sentences || n_sentences < 1) return 0;
    const char *article = m == &EXTRA_DE ? "ART" : "DT";
    size_t last_sentence = 0;
    for (size_t n = 0; n + 1 < n_sentences; n++) {
        if (!extra_is_paragraph_end(text, sentences, n_sentences, n)) continue;
        ll_sentence *last = &sentences[last_sentence];
        ll_sentence *next = &sentences[n + 1];
        ll_token *lt = last->tokens;
        size_t lnt = last->n_tokens;
        ll_token *nt = next->tokens;
        size_t nnt = next->n_tokens;
        if (lnt >= 2 && nnt >= 2) {
            size_t idx = 1;
            const char *ltok = lt[idx].text ? lt[idx].text : "";
            const char *ntok = nt[idx].text ? nt[idx].text : "";
            /* QUOTES_REGEX = [’'"„“”»«‚‘›‹()\[\]] */
            uint32_t quote = 0;
            size_t quote_len = ltok[0] ? ll_utf8_decode(ltok, &quote) : 0;
            int quote_match = quote_len > 0 && !ltok[quote_len] &&
                              strstr("’'\"„“”»«‚‘›‹()[]", ltok) != NULL;
            if (quote_match && strcmp(ltok, ntok) == 0) {
                if (lnt <= idx + 1 || nnt <= idx + 1) {
                    last_sentence = n + 1;
                    continue;
                }
                idx++;
                ltok = lt[idx].text ? lt[idx].text : "";
                ntok = nt[idx].text ? nt[idx].text : "";
            }
            if (str_first_is_letter(ltok)) {
                if (lnt > idx + 1 && tok_has_pos_prefix(&lt[idx], article) &&
                    strcmp(ltok, ntok) == 0) {
                    if (nnt <= idx + 1) {
                        last_sentence = n + 1;
                        continue;
                    }
                    idx++;
                    ltok = lt[idx].text ? lt[idx].text : "";
                    ntok = nt[idx].text ? nt[idx].text : "";
                }
                if (str_first_is_letter(ltok) && strcmp(ltok, ntok) == 0) {
                    /* LT quirk: endPos is the relative end of the first token
                     * in the last sentence, then reused with nextPos for the
                     * next sentence match. */
                    size_t end_rel = lt[idx].end - last->start;
                    size_t start1 = lt[1].start;
                    size_t end1 = last->start + end_rel;
                    size_t start2 = next->start + (nt[1].start - next->start);
                    size_t end2 = next->start + end_rel;
                    if (start1 < end1) {
                        if (ll_native_push_match(out, rule, start1, end1, m->para_repeat_msg, "",
                                                 NULL, 0) != 0)
                            return -1;
                        if (ll_native_push_match(out, rule, start2, end2, m->para_repeat_msg, "",
                                                 NULL, 0) != 0)
                            return -1;
                    }
                }
            }
        }
        last_sentence = n + 1;
    }
    return 0;
}

static int punctuation_paragraph_end2_match(ll_language *lang, ll_rule *rule, const char *text,
                                            ll_sentence *sentences, size_t n_sentences,
                                            ll_rule_match_vec *out) {
    const extra_msgs *m = (const extra_msgs *)rule_data(lang, rule);
    if (!m || !sentences) return 0;
    int token_count = 0;
    for (size_t n = 0; n < n_sentences; n++) {
        ll_sentence *s = &sentences[n];
        for (size_t ti = 0; ti < s->n_tokens; ti++) {
            ll_token *tok = &s->tokens[ti];
            if (!tok_is_nonword(tok) && !tok_is_sent_start(tok)) token_count++;
        }
        ll_token *last = NULL;
        for (size_t ti = s->n_tokens; ti > 0; ti--) {
            if (!tok_is_sent_start(&s->tokens[ti - 1])) {
                last = &s->tokens[ti - 1];
                break;
            }
        }
        int para_end = extra_is_paragraph_end(text, sentences, n_sentences, n);
        if (para_end && token_count > 10 && last && !tok_is_nonword(last)) {
            const char *lt = last->text ? last->text : "";
            int has_punct = lt[0] && !lt[1] &&
                            (lt[0] == ':' || lt[0] == '.' || lt[0] == '?' || lt[0] == '!' ||
                             strcmp(lt, "…") == 0);
            if (!has_punct) {
                size_t ll = strlen(lt);
                char *sug = (char *)malloc(ll + 2);
                if (!sug) return -1;
                memcpy(sug, lt, ll);
                sug[ll] = '.';
                sug[ll + 1] = '\0';
                const char *sugs[1] = {sug};
                int rc = ll_native_push_match(out, rule, last->start, last->end,
                                              m->punct_para_msg, "", sugs, 1);
                free(sug);
                if (rc != 0) return -1;
            }
        }
        if (para_end) token_count = 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Registration                                                        */
/* ------------------------------------------------------------------ */

static const char *const ES_BRACKET_START[] = {"[", "(", "{", "“", "«", "\"", "'", "‘"};
static const char *const ES_BRACKET_END[] = {"]", ")", "}", "”", "»", "\"", "'", "’"};
static const unpaired_cfg CFG_ES_BRACKETS = {ES_BRACKET_START, ES_BRACKET_END, 8,
                                              UNPAIRED_SPANISH, &EXTRA_ES};
static const unpaired_cfg CFG_CA_BRACKETS = {ES_BRACKET_START, ES_BRACKET_END, 8,
                                              UNPAIRED_CATALAN, &EXTRA_CA};

static const char *const GL_BRACKET_START[] = {"[", "(", "{", "“", "«", "»", "‘", "\"", "'"};
static const char *const GL_BRACKET_END[] = {"]", ")", "}", "”", "»", "«", "’", "\"", "'"};
static const unpaired_cfg CFG_GL_BRACKETS = {GL_BRACKET_START, GL_BRACKET_END, 9, 0, &EXTRA_GL};

static const char *const IT_BRACKET_START[] = {"[", "(", "{", "»", "«"};
static const char *const IT_BRACKET_END[] = {"]", ")", "}", "«", "»"};
static const unpaired_cfg CFG_IT_BRACKETS = {IT_BRACKET_START, IT_BRACKET_END, 5, 0, &EXTRA_IT};

static const char *const DA_BRACKET_START[] = {"[", "(", "{", "\"", "”"};
static const char *const DA_BRACKET_END[] = {"]", ")", "}", "\"", "”"};
static const unpaired_cfg CFG_DA_BRACKETS = {DA_BRACKET_START, DA_BRACKET_END, 5, 0, &EXTRA_DA};

static const char *const SK_BRACKET_START[] = {"[", "(", "{", "„", "»", "«", "\""};
static const char *const SK_BRACKET_END[] = {"]", ")", "}", "“", "«", "»", "\""};
static const unpaired_cfg CFG_SK_BRACKETS = {SK_BRACKET_START, SK_BRACKET_END, 7, 0, &EXTRA_SK};

static const char *const RO_BRACKET_START[] = {"[", "(", "{", "„", "«", "»"};
static const char *const RO_BRACKET_END[] = {"]", ")", "}", "”", "»", "«"};
static const unpaired_cfg CFG_RO_BRACKETS = {RO_BRACKET_START, RO_BRACKET_END, 6, 0, &EXTRA_RO};

static const char *const EN_BRACKET_START[] = {"[", "(", "{"};
static const char *const EN_BRACKET_END[] = {"]", ")", "}"};
static const unpaired_cfg CFG_EN_BRACKETS = {EN_BRACKET_START, EN_BRACKET_END, 3, 0, &EXTRA_EN};

/* French uses only square/round/curly brackets (French dialog can contain
 * multiple sentences, so « » and ’ are deliberately not paired). */
static const char *const FR_BRACKET_START[] = {"[", "(", "{"};
static const char *const FR_BRACKET_END[] = {"]", ")", "}"};
static const unpaired_cfg CFG_FR_BRACKETS = {FR_BRACKET_START, FR_BRACKET_END, 3, 0, &EXTRA_FR};

/* GenericUnpairedBracketsRule defaults. */
static const char *const AST_BRACKET_START[] = {"[", "(", "{", "\"", "'"};
static const char *const AST_BRACKET_END[] = {"]", ")", "}", "\"", "'"};
static const unpaired_cfg CFG_AST_BRACKETS = {AST_BRACKET_START, AST_BRACKET_END, 5, 0, &EXTRA_AST};

static const char *const PT_BRACKET_START[] = {"[", "(", "{", "\"", "“"};
static const char *const PT_BRACKET_END[] = {"]", ")", "}", "\"", "”"};

/* Portuguese has two message bundles: [0] = pt-BR, [1] = the others. */
static const unpaired_cfg CFG_PT_BRACKETS[2] = {
    {PT_BRACKET_START, PT_BRACKET_END, 5, 0, &EXTRA_PT_BR},
    {PT_BRACKET_START, PT_BRACKET_END, 5, 0, &EXTRA_PT_PT}};
static const word_repeat_cfg WR_CFG_PT[2] = {{&EXTRA_PT_BR, WR_PORTUGUESE},
                                             {&EXTRA_PT_PT, WR_PORTUGUESE}};
static const wrb_cfg WRB_CFG_PT[2] = {{&EXTRA_PT_BR, WRB_PORTUGUESE},
                                      {&EXTRA_PT_PT, WRB_PORTUGUESE}};
static const long_sentence_cfg LS_CFG_PT[2] = {{&EXTRA_PT_BR, 50}, {&EXTRA_PT_PT, 50}};
static const long_paragraph_cfg LP_CFG_PT[2] = {{&EXTRA_PT_BR, 220}, {&EXTRA_PT_PT, 220}};

static const quotes_cfg CFG_EN_QUOTES = {&EXTRA_EN, EN_QUOTE_START, EN_QUOTE_END, 4, 1};
static const quotes_cfg CFG_DE_QUOTES = {&EXTRA_DE, DE_QUOTE_START, DE_QUOTE_END, 8, 0};
static const unpaired_cfg CFG_DE_BRACKETS = {EN_BRACKET_START, EN_BRACKET_END, 3, 0, &EXTRA_DE};
static const word_repeat_cfg WR_CFG_DE = {&EXTRA_DE, WR_GERMAN};
static const wrb_cfg WRB_CFG_DE = {&EXTRA_DE, WRB_GERMAN};
static const long_sentence_cfg LS_CFG_DE = {&EXTRA_DE, 40};
static const long_paragraph_cfg LP_CFG_DE = {&EXTRA_DE, 220};

static const word_repeat_cfg WR_CFG_ES = {&EXTRA_ES, WR_SPANISH};
static const word_repeat_cfg WR_CFG_IT = {&EXTRA_IT, WR_ITALIAN};
static const word_repeat_cfg WR_CFG_EN = {&EXTRA_EN, WR_ENGLISH};
static const word_repeat_cfg WR_CFG_SK = {&EXTRA_SK, WR_GENERIC};
static const word_repeat_cfg WR_CFG_RO = {&EXTRA_RO, WR_GENERIC};

static const wrb_cfg WRB_CFG_ES = {&EXTRA_ES, WRB_SPANISH};
static const wrb_cfg WRB_CFG_EN = {&EXTRA_EN, WRB_ENGLISH};
static const wrb_cfg WRB_CFG_RO = {&EXTRA_RO, WRB_ROMANIAN};

static const long_sentence_cfg LS_CFG_ES = {&EXTRA_ES, 60};
static const long_sentence_cfg LS_CFG_GL = {&EXTRA_GL, 50};
static const long_sentence_cfg LS_CFG_EN = {&EXTRA_EN, 40};
static const long_sentence_cfg LS_CFG_FR = {&EXTRA_FR, 40};

static const long_paragraph_cfg LP_CFG_ES = {&EXTRA_ES, 220};
static const long_paragraph_cfg LP_CFG_GL = {&EXTRA_GL, 220};
static const long_paragraph_cfg LP_CFG_EN = {&EXTRA_EN, 220};
static const long_paragraph_cfg LP_CFG_FR = {&EXTRA_FR, 220};

static int init_portuguese(ll_language *lang, const char *code, const extra_msgs *m, char *err,
                           size_t errsz) {
    int v = m == &EXTRA_PT_BR ? 0 : 1;
    const char *style = ll_portuguese_category(code, "STYLE");
    if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets, "PUNCTUATION",
                           ll_portuguese_category(code, "PUNCTUATION"), "typographical", NULL, 0,
                           0, NULL, unpaired_brackets_text_match, (void *)&CFG_PT_BRACKETS[v],
                           NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE", style,
                           "style", NULL, 0, 1, NULL, long_sentence_text_match,
                           (void *)&LS_CFG_PT[v], NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE", style,
                           "style", NULL, 1, 1, NULL, long_paragraph_text_match,
                           (void *)&LP_CFG_PT[v], NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH", m->ws_para_desc, "STYLE", style, "style",
                           NULL, 1, 0, NULL, whitespace_paragraph_text_match, (void *)m, NULL,
                           err, errsz) != 0 ||
        ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH_BEGIN", m->ws_para_begin_desc, "STYLE",
                           style, "style", NULL, 1, 0, whitespace_paragraph_begin_match, NULL,
                           (void *)m, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "EMPTY_LINE", m->empty_line_desc, "STYLE", style, "style", NULL,
                           1, 0, NULL, empty_line_text_match, (void *)m, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "PARAGRAPH_REPEAT_BEGINNING_RULE", m->para_repeat_desc, "STYLE",
                           style, "style", NULL, 1, 0, NULL, para_repeat_match, (void *)m, NULL,
                           err, errsz) != 0 ||
        ll_native_add_rule(lang, "PORTUGUESE_WORD_REPEAT_RULE", m->desc_repetition, "REPETITIONS",
                           ll_portuguese_category(code, "REPETITIONS"), "duplication", NULL, 0, 0,
                           word_repeat_match, NULL, (void *)&WR_CFG_PT[v], NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "PORTUGUESE_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin,
                           "STYLE", style, "style", NULL, 0, 0, NULL, wrb_text_match,
                           (void *)&WRB_CFG_PT[v], NULL, err, errsz) != 0)
        return -1;
    return 0;
}

static int init_german(ll_language *lang, char *err, size_t errsz) {
    static const char klammern[] = "https://languagetool.org/insights/de/beitrag/klammern/";
    const extra_msgs *m = &EXTRA_DE;
    const struct {
        const char *id, *name, *cat_id, *cat_name, *type, *url;
        int off, picky;
        int (*match)(ll_language *, ll_rule *, ll_token *, size_t, const char *,
                     ll_rule_match_vec *);
        int (*text_match)(ll_language *, ll_rule *, const char *, ll_sentence *, size_t,
                          ll_rule_match_vec *);
        const void *data;
    } rules[] = {
        {"UNPAIRED_BRACKETS", m->desc_unpaired_brackets, "PUNCTUATION", "Zeichensetzung",
         "typographical", klammern, 0, 0, NULL, unpaired_brackets_text_match, &CFG_DE_BRACKETS},
        {"DE_UNPAIRED_QUOTES", m->desc_unpaired_quotes, "PUNCTUATION", "Zeichensetzung",
         "typographical", klammern, 0, 0, NULL, unpaired_quotes_text_match, &CFG_DE_QUOTES},
        {"WHITESPACE_PARAGRAPH", m->ws_para_desc, "STYLE", "Stil", "style", NULL, 1, 0, NULL,
         whitespace_paragraph_text_match, m},
        {"WHITESPACE_PARAGRAPH_BEGIN", m->ws_para_begin_desc, "STYLE", "Stil", "style", NULL, 1, 0,
         whitespace_paragraph_begin_match, NULL, m},
        {"EMPTY_LINE", m->empty_line_desc, "STYLE", "Stil", "style", NULL, 1, 0, NULL,
         empty_line_text_match, m},
        {"TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE", "Stil", "style", NULL, 1, 1, NULL,
         long_paragraph_text_match, &LP_CFG_DE},
        {"GERMAN_WORD_REPEAT_RULE", m->desc_repetition, "REDUNDANCY", "Redundanz", "duplication",
         NULL, 0, 0, word_repeat_match, NULL, &WR_CFG_DE},
        {"GERMAN_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin, "REPETITIONS_STYLE",
         "Wiederholungen (Stil)", "style", NULL, 0, 0, NULL, wrb_text_match, &WRB_CFG_DE},
        {"TOO_LONG_SENTENCE_DE", m->long_sentence_desc, "STYLE", "Stil", "style", NULL, 0, 1, NULL,
         long_sentence_text_match, &LS_CFG_DE},
        {"GERMAN_PARAGRAPH_REPEAT_BEGINNING_RULE", m->para_repeat_desc, "STYLE", "Stil", "style",
         NULL, 1, 0, NULL, para_repeat_match, m},
    };
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++)
        if (ll_native_add_rule(lang, rules[i].id, rules[i].name, rules[i].cat_id,
                               rules[i].cat_name, rules[i].type, rules[i].url, rules[i].off,
                               rules[i].picky, rules[i].match, rules[i].text_match,
                               (void *)rules[i].data, NULL, err, errsz) != 0)
            return -1;
    return 0;
}

static const word_repeat_cfg WR_CFG_CA = {&EXTRA_CA, WR_CATALAN};
static const wrb_cfg WRB_CFG_CA = {&EXTRA_CA, WRB_CATALAN};
static const long_sentence_cfg LS_CFG_CA = {&EXTRA_CA, 60};

static int init_catalan(ll_language *lang, char *err, size_t errsz) {
    const extra_msgs *m = &EXTRA_CA;
    if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets, "PUNCTUATION",
                           "Puntuació", "typographical", NULL, 0, 0, NULL,
                           unpaired_brackets_text_match, (void *)&CFG_CA_BRACKETS, NULL, err,
                           errsz) != 0 ||
        ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE", "Estil",
                           "style", NULL, 0, 1, NULL, long_sentence_text_match,
                           (void *)&LS_CFG_CA, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "CATALAN_WORD_REPEAT_RULE", m->desc_repetition, "MISC",
                           "Miscel·lània", "duplication", NULL, 0, 0, word_repeat_match, NULL,
                           (void *)&WR_CFG_CA, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "CATALAN_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin,
                           "REPETITIONS_STYLE", "Repeticions (estil)", "style", NULL, 0, 1, NULL,
                           wrb_text_match, (void *)&WRB_CFG_CA, NULL, err, errsz) != 0)
        return -1;
    return 0;
}

static int init_extra_rules(ll_language *lang, const char *lang_code,
                            const char *data_dir, char *err, size_t errsz) {
    (void)data_dir;
    if (!lang) return 0;
    const extra_msgs *m = extra_msgs_for_code(lang_code);
    if (!m) return 0;
    if (ll_is_portuguese_code(lang_code)) return init_portuguese(lang, lang_code, m, err, errsz);
    if (ll_is_german_code(lang_code)) return init_german(lang, err, errsz);
    if (ll_is_catalan_code(lang_code)) return init_catalan(lang, err, errsz);
    int is_es = strcmp(lang_code, "es") == 0;
    int is_gl = strcmp(lang_code, "gl") == 0;
    int is_it = strcmp(lang_code, "it") == 0;
    int is_da = strcmp(lang_code, "da") == 0;
    int is_sk = strcmp(lang_code, "sk") == 0;
    int is_ro = strcmp(lang_code, "ro") == 0;
    int is_en = strncmp(lang_code, "en", 2) == 0 && (lang_code[2] == '\0' || lang_code[2] == '-');
    int is_fr = strcmp(lang_code, "fr") == 0;
    int is_ast = strcmp(lang_code, "ast") == 0;

    if (is_es) {
        if (ll_native_add_rule(lang, "ES_UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Puntuación", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_ES_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "ES_QUESTION_MARK",
                               "Signos de exclamación / interrogación desparejados", "TYPOGRAPHY",
                               "Tipografía", "typographical", NULL, 0, 0, NULL,
                               question_mark_text_match, NULL, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "SPANISH_WORD_REPEAT_RULE", m->desc_repetition, "MISC",
                               "Varios", "duplication", NULL, 0, 0, word_repeat_match, NULL,
                               (void *)&WR_CFG_ES, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE",
                               "Estilo", "style", NULL, 0, 1, NULL, long_sentence_text_match,
                               (void *)&LS_CFG_ES, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE",
                               "Estilo", "style", NULL, 1, 1, NULL, long_paragraph_text_match,
                               (void *)&LP_CFG_ES, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "SPANISH_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin,
                               "REPETITIONS_STYLE", "Repeticiones (estilo)", "style", NULL, 0, 1,
                               NULL, wrb_text_match, (void *)&WRB_CFG_ES, NULL, err, errsz) != 0)
            return -1;
    } else if (is_gl) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Puntuación", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_GL_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE",
                               "Estilo", "style", NULL, 0, 1, NULL, long_sentence_text_match,
                               (void *)&LS_CFG_GL, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE",
                               "Estilo", "style", NULL, 1, 1, NULL, long_paragraph_text_match,
                               (void *)&LP_CFG_GL, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH", m->ws_para_desc, "STYLE", "Estilo",
                               "style", NULL, 1, 0, NULL, whitespace_paragraph_text_match,
                               (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH_BEGIN", m->ws_para_begin_desc, "STYLE",
                               "Estilo", "style", NULL, 1, 0, whitespace_paragraph_begin_match,
                               NULL, (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "EMPTY_LINE", m->empty_line_desc, "STYLE", "Estilo", "style",
                               NULL, 1, 0, NULL, empty_line_text_match, (void *)m, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "PARAGRAPH_REPEAT_BEGINNING_RULE", m->para_repeat_desc,
                               "STYLE", "Estilo", "style", NULL, 1, 0, NULL, para_repeat_match,
                               (void *)m, NULL, err, errsz) != 0)
            return -1;
    } else if (is_it) {
        if (ll_native_add_rule(lang, "WHITESPACE_PUNCTUATION", m->desc_ws_punct, "TYPOGRAPHY",
                               "Tipografia", "whitespace", NULL, 0, 0, ws_punct_match, NULL,
                               (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Punteggiatura", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_IT_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "ITALIAN_WORD_REPEAT_RULE", m->desc_repetition, "MISC",
                               "Altre", "duplication", NULL, 0, 0, word_repeat_match, NULL,
                               (void *)&WR_CFG_IT, NULL, err, errsz) != 0)
            return -1;
    } else if (is_da) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Tegnsætning", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_DA_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
    } else if (is_sk) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Interpunkcia", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_SK_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "WORD_REPEAT_RULE", m->desc_repetition, "MISC", "Rôzne",
                               "duplication", NULL, 0, 0, word_repeat_match, NULL,
                               (void *)&WR_CFG_SK, NULL, err, errsz) != 0)
            return -1;
    } else if (is_ro) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Punctuation", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_RO_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "WORD_REPEAT_RULE", m->desc_repetition, "MISC", "Diverse",
                               "duplication", NULL, 0, 0, word_repeat_match, NULL,
                               (void *)&WR_CFG_RO, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "ROMANIAN_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin,
                               "REPETITIONS_STYLE", "Repetitions (Style)", "style", NULL, 0, 0,
                               NULL, wrb_text_match, (void *)&WRB_CFG_RO, NULL, err, errsz) != 0)
            return -1;
    } else if (is_ast) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Puntuación", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_AST_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
    } else if (is_fr) {
        if (ll_native_add_rule(lang, "UNPAIRED_BRACKETS", m->desc_unpaired_brackets,
                               "PUNCTUATION", "Ponctuation", "typographical", NULL, 0, 0, NULL,
                               unpaired_brackets_text_match, (void *)&CFG_FR_BRACKETS, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE", "Style",
                               "style", NULL, 0, 1, NULL, long_sentence_text_match,
                               (void *)&LS_CFG_FR, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE",
                               "Style", "style", NULL, 1, 1, NULL, long_paragraph_text_match,
                               (void *)&LP_CFG_FR, NULL, err, errsz) != 0)
            return -1;
    } else if (is_en) {
        if (ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH", m->ws_para_desc, "STYLE", "Style",
                               "style", NULL, 1, 0, NULL, whitespace_paragraph_text_match,
                               (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "WHITESPACE_PARAGRAPH_BEGIN", m->ws_para_begin_desc, "STYLE",
                               "Style", "style", NULL, 1, 0, whitespace_paragraph_begin_match,
                               NULL, (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "EMPTY_LINE", m->empty_line_desc, "STYLE", "Style", "style",
                               NULL, 1, 0, NULL, empty_line_text_match, (void *)m, NULL, err,
                               errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_SENTENCE", m->long_sentence_desc, "STYLE", "Style",
                               "style", "https://languagetool.org/insights/post/splitting-long-sentences/",
                               0, 1, NULL, long_sentence_text_match, (void *)&LS_CFG_EN, NULL,
                               err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "TOO_LONG_PARAGRAPH", m->long_paragraph_desc, "STYLE",
                               "Style", "style", NULL, 1, 1, NULL, long_paragraph_text_match,
                               (void *)&LP_CFG_EN, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "PARAGRAPH_REPEAT_BEGINNING_RULE", m->para_repeat_desc,
                               "STYLE", "Style", "style", NULL, 1, 0, NULL, para_repeat_match,
                               (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "PUNCTUATION_PARAGRAPH_END2", m->punct_para_desc,
                               "PUNCTUATION", "Punctuation", "grammar", NULL, 1, 0, NULL,
                               punctuation_paragraph_end2_match, (void *)m, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(
                lang, "EN_UNPAIRED_BRACKETS", m->desc_unpaired_brackets, "PUNCTUATION",
                "Punctuation", "typographical",
                "https://languagetool.org/insights/post/punctuation-guide/#what-are-parentheses", 0,
                0, NULL, unpaired_brackets_text_match, (void *)&CFG_EN_BRACKETS, NULL, err,
                errsz) != 0)
            return -1;
        if (ll_native_add_rule(
                lang, "EN_UNPAIRED_QUOTES", m->desc_unpaired_quotes, "PUNCTUATION", "Punctuation",
                "typographical",
                "https://languagetool.org/insights/post/punctuation-guide/#what-are-quotation-marks",
                0, 0, NULL, unpaired_quotes_text_match, (void *)&CFG_EN_QUOTES, NULL, err,
                errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "ENGLISH_WORD_REPEAT_RULE", m->desc_repetition, "MISC",
                               "Miscellaneous", "duplication", NULL, 0, 0, word_repeat_match,
                               NULL, (void *)&WR_CFG_EN, NULL, err, errsz) != 0)
            return -1;
        if (ll_native_add_rule(lang, "ENGLISH_WORD_REPEAT_BEGINNING_RULE", m->desc_rep_begin,
                               "REPETITIONS_STYLE", "Repetitions (Style)", "style", NULL, 0, 0,
                               NULL, wrb_text_match, (void *)&WRB_CFG_EN, NULL, err, errsz) != 0)
            return -1;
    }
    return 0;
}

int ll_generic_native_rules_init_extra(ll_language *lang, const char *lang_code,
                                       const char *data_dir, char *err, size_t errsz) {
    if (init_extra_rules(lang, lang_code, data_dir, err, errsz) != 0) return -1;
    /* The long sentence/paragraph descriptions name the word limit. */
    for (size_t i = 0; lang && i < lang->n_native_rules; i++) {
        ll_native_rule *nr = &lang->native_rules[i];
        int limit = 0;
        if (nr->text_match == long_sentence_text_match)
            limit = ((const long_sentence_cfg *)nr->data)->max_words;
        else if (nr->text_match == long_paragraph_text_match)
            limit = ((const long_paragraph_cfg *)nr->data)->max_words;
        if (!limit) continue;
        char *name = format_int_msg(nr->rule.name, limit);
        if (!name) return -1;
        nr->rule.name = ll_arena_strdup(&lang->arena, name);
        free(name);
    }
    return 0;
}
