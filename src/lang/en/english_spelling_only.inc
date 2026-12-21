/* Generated from LanguageTool 6.8 AbstractEnglishSpellerRule.getOnlySuggestions.
 * Patterns are Java regexes matched against the whole misspelled word (case-sensitive). */
enum { EN_ONLY_REPLACE = 0, EN_ONLY_FIXED = 1, EN_ONLY_FIXED2 = 2 };
typedef struct {
    const char *pattern;
    int kind;
    const char *from;
    const char *to;
    const char *fixed;
    const char *fixed2;
} en_only_entry;
static const en_only_entry EN_ONLY_SUGGESTIONS[] = {
    { "[Pp]rofileration", EN_ONLY_REPLACE, "rofileration", "roliferation", NULL, NULL }, /* PROFILERATION */
    { "[Cc]emetary", EN_ONLY_REPLACE, "emetary", "emetery", NULL, NULL }, /* CEMETARY */
    { "[Cc]emetaries", EN_ONLY_REPLACE, "emetaries", "emeteries", NULL, NULL }, /* CEMETARIES */
    { "[Bb]asicly", EN_ONLY_REPLACE, "asicly", "asically", NULL, NULL }, /* BASICLY */
    { "[Bb]eleives?", EN_ONLY_REPLACE, "eleive", "elieve", NULL, NULL }, /* BELEIVES */
    { "[Bb]elives?", EN_ONLY_REPLACE, "elive", "elieve", NULL, NULL }, /* BELIVES */
    { "[Bb]izzare", EN_ONLY_REPLACE, "izzare", "izarre", NULL, NULL }, /* BIZZARE */
    { "[Cc]ompletly", EN_ONLY_REPLACE, "ompletly", "ompletely", NULL, NULL }, /* COMPLETLY */
    { "[Dd]issapears?", EN_ONLY_REPLACE, "issapear", "isappear", NULL, NULL }, /* DISSAPEARS */
    { "[Ff]arenheit", EN_ONLY_REPLACE, "arenheit", "ahrenheit", NULL, NULL }, /* FARENHEIT */
    { "[Ff]reinds?", EN_ONLY_REPLACE, "reind", "riend", NULL, NULL }, /* FREINDS */
    { "[Ii]ncidently", EN_ONLY_REPLACE, "ncidently", "ncidentally", NULL, NULL }, /* INCIDENTLY */
    { "[Ii]nterupts?", EN_ONLY_REPLACE, "nterupt", "nterrupt", NULL, NULL }, /* INTERUPTS */
    { "[Ll]ollypops?", EN_ONLY_REPLACE, "ollypop", "ollipop", NULL, NULL }, /* LOLLYPOPS */
    { "[Oo]cassions?", EN_ONLY_REPLACE, "cassion", "ccasion", NULL, NULL }, /* OCASSIONS */
    { "[Oo]ccurances?", EN_ONLY_REPLACE, "ccurance", "ccurrence", NULL, NULL }, /* OCCURANCES */
    { "[Pp]ersistant", EN_ONLY_REPLACE, "ersistant", "ersistent", NULL, NULL }, /* PERSISTANT */
    { "[Pp]eices?", EN_ONLY_REPLACE, "eice", "iece", NULL, NULL }, /* PEICES */
    { "[Ss]eiges?", EN_ONLY_REPLACE, "eige", "iege", NULL, NULL }, /* SEIGES */
    { "[Ss]upercedes?", EN_ONLY_REPLACE, "upercede", "upersede", NULL, NULL }, /* SUPERCEDES */
    { "[Tt]hreshholds?", EN_ONLY_REPLACE, "hreshhold", "hreshold", NULL, NULL }, /* THRESHHOLDS */
    { "[Tt]ommorrows?", EN_ONLY_REPLACE, "ommorrow", "omorrow", NULL, NULL }, /* TOMMORROWS */
    { "[Tt]ounges?", EN_ONLY_REPLACE, "ounge", "ongue", NULL, NULL }, /* TOUTES */
    { "[Ww]ierd", EN_ONLY_REPLACE, "ierd", "eird", NULL, NULL }, /* WIERD */
    { "[Ss]argent", EN_ONLY_REPLACE, "argent", "ergeant", NULL, NULL }, /* SARGENT */
    { "swimmed", EN_ONLY_FIXED, NULL, NULL, "swam", NULL }, /* SWIMMED */
    { "misspelt", EN_ONLY_FIXED, NULL, NULL, "misspelled", NULL }, /* MISSPELT */
    { "[Ad]hoc", EN_ONLY_FIXED, NULL, NULL, "ad hoc", NULL }, /* ADHOC */
    { "[De]eactive", EN_ONLY_FIXED, NULL, NULL, "inactive", NULL }, /* DEACTIVE */
    { "[Hh]ubspot", EN_ONLY_FIXED, NULL, NULL, "HubSpot", NULL }, /* HUBSPOT */
    { "[Uu]rl", EN_ONLY_FIXED, NULL, NULL, "URL", NULL }, /* URL */
    { "[Hh]ttp", EN_ONLY_FIXED, NULL, NULL, "HTTP", NULL }, /* HTTP */
    { "[Hh]ttps", EN_ONLY_FIXED, NULL, NULL, "HTTPS", NULL }, /* HTTPS */
    { "[Ff]yi", EN_ONLY_FIXED, NULL, NULL, "FYI", NULL }, /* FYI */
    { "european", EN_ONLY_FIXED, NULL, NULL, "European", NULL }, /* EUROPEAN */
    { "europeans", EN_ONLY_FIXED, NULL, NULL, "Europeans", NULL }, /* EUROPEANS */
    { "[Dd]evops", EN_ONLY_FIXED, NULL, NULL, "DevOps", NULL }, /* DEVOPS */
    { "microsoft", EN_ONLY_FIXED, NULL, NULL, "Microsoft", NULL }, /* MICROSOFT */
    { "[Ll]anguagetool", EN_ONLY_FIXED, NULL, NULL, "LanguageTool", NULL }, /* LANGUAGETOOL */
    { "[hH]on[kg]kong", EN_ONLY_FIXED, NULL, NULL, "Hong Kong", NULL }, /* HONGKONG */
    { "october", EN_ONLY_FIXED, NULL, NULL, "October", NULL }, /* OCTOBER */
    { "september", EN_ONLY_FIXED, NULL, NULL, "September", NULL }, /* SEPTEMBER */
    { "december", EN_ONLY_FIXED, NULL, NULL, "December", NULL }, /* DECEMBER */
    { "november", EN_ONLY_FIXED, NULL, NULL, "November", NULL }, /* NOVEMBER */
    { "april", EN_ONLY_FIXED, NULL, NULL, "April", NULL }, /* APRIL */
    { "afaik", EN_ONLY_FIXED, NULL, NULL, "AFAIK", NULL }, /* AFAIK */
    { "january", EN_ONLY_FIXED, NULL, NULL, "January", NULL }, /* JANUARY */
    { "[Aa]dmittingly", EN_ONLY_REPLACE, "dmittingly", "dmittedly", NULL, NULL }, /* ADMITTINGLY */
    { "english", EN_ONLY_FIXED, NULL, NULL, "English", NULL }, /* ENGLISH */
    { "spanish", EN_ONLY_FIXED, NULL, NULL, "Spanish", NULL }, /* SPANISH */
    { "undeterministic", EN_ONLY_FIXED, NULL, NULL, "nondeterministic", NULL }, /* UNDETERMINISTIC */
    { "[Ww]dyt", EN_ONLY_FIXED, NULL, NULL, "WDYT", NULL }, /* WDYT */
    { "intransparent(ly)?", EN_ONLY_REPLACE, "in", "un", NULL, NULL }, /* INTRANSPARENT */
    { "[UuIi]ncompliant", EN_ONLY_FIXED, NULL, NULL, "non-compliant", NULL }, /* UNCOMPLIANT */
    { "ux", EN_ONLY_FIXED, NULL, NULL, "UX", NULL }, /* UX */
    { "[Gg]itlab", EN_ONLY_FIXED, NULL, NULL, "GitLab", NULL }, /* GITLAB */
    { "[Bb]onafide", EN_ONLY_REPLACE, "onafide", "ona fide", NULL, NULL }, /* BONAFIDE */
    { "[Aa]llright", EN_ONLY_REPLACE, "llright", "lright", NULL, NULL }, /* ALLRIGHT */
    { "[Aa]ddons?", EN_ONLY_REPLACE, "ddon", "dd-on", NULL, NULL }, /* ADDON */
    { "[Ww]hereever", EN_ONLY_REPLACE, "hereever", "herever", NULL, NULL }, /* WHEREEVER */
    { "[Ww]hatsapp", EN_ONLY_FIXED, NULL, NULL, "WhatsApp", NULL }, /* WHATSAPP */
    { "[Uu]ninspirational", EN_ONLY_REPLACE, "ninspirational", "ninspiring", NULL, NULL }, /* UNINSPIRATIONAL */
    { "jetlagged", EN_ONLY_FIXED, NULL, NULL, "jet-lagged", NULL }, /* JETLAGGED */
    { "[Mm]acbooks?", EN_ONLY_REPLACE, "acbook", "acBook", NULL, NULL }, /* MACBOOK */
    { "[Ll]ikelyhood", EN_ONLY_REPLACE, "ikelyhood", "ikelihood", NULL, NULL }, /* LIKELYHOOD */
    { "[Uu]necessary", EN_ONLY_REPLACE, "necessary", "nnecessary", NULL, NULL }, /* UNECESSARY */
    { "[Ff]orseeable", EN_ONLY_REPLACE, "orseeable", "oreseeable", NULL, NULL }, /* FORSEEABLE */
    { "[Uu]nforseeable", EN_ONLY_REPLACE, "orseeable", "oreseeable", NULL, NULL }, /* UNFORSEEABLE */
    { "[Ff]orseeably", EN_ONLY_REPLACE, "orseeably", "oreseeably", NULL, NULL }, /* FORSEEABLY */
    { "[Uu]nforseeably", EN_ONLY_REPLACE, "orseeably", "oreseeably", NULL, NULL }, /* UNFORSEEABLY */
    { "[Qq]uill?bot", EN_ONLY_FIXED, NULL, NULL, "QuillBot", NULL }, /* QUILLBOT1 */
    { "QuilBot", EN_ONLY_FIXED, NULL, NULL, "QuillBot", NULL }, /* QUILLBOT2 */
    { "QuillBots", EN_ONLY_FIXED2, NULL, NULL, "QuillBot's", "QuillBot" }, /* QUILLBOT_POS */
    { "[Qq]uill?bots", EN_ONLY_FIXED2, NULL, NULL, "QuillBot's", "QuillBot" }, /* QUILLBOT1_POS */
    { "QuilBots", EN_ONLY_FIXED2, NULL, NULL, "QuillBot's", "QuillBot" }, /* QUILLBOT2_POS */
    { "tv", EN_ONLY_FIXED2, NULL, NULL, "TV", "to" }, /* TV */
    { "[Jj]ist", EN_ONLY_FIXED2, NULL, NULL, "just", "gist" }, /* JIST */
};
