/* Word and tag lists of GermanTagger, AdjectiveTags and VerbPrefixes. */

static const char *const separable_prefixes[] = {
    "gegeneinander", "durcheinander", "nebeneinander", "übereinander", "aufeinander", "auseinander",
    "beieinander", "aneinander", "ineinander", "zueinander", "gegenüber", "beisammen", "gegenüber",
    "hernieder", "rückwärts", "wiederauf", "wiederein", "wiederher", "zufrieden", "zwangsvor", "entgegen",
    "hinunter", "abhanden", "aufrecht", "aufwärts", "auswärts", "beiseite", "danieder", "drauflos",
    "einwärts", "herunter", "hindurch", "verrückt", "vorwärts", "zunichte", "zusammen", "zwangsum",
    "zwischen", "abseits", "abwärts", "entlang", "hinfort", "ähnlich", "daneben", "general", "herüber",
    "hierher", "hierhin", "hinüber", "schwarz", "trocken", "überein", "vorlieb", "vorüber", "wichtig",
    "zurecht", "zuwider", "hinweg", "allein", "besser", "daheim", "doppel", "feinst", "fertig", "herauf",
    "heraus", "herbei", "hinauf", "hinaus", "hinein", "kaputt", "kennen", "kürzer", "mittag", "nieder",
    "runter", "sicher", "sitzen", "voraus", "vorbei", "vorweg", "weiter", "wieder", "zugute", "zurück",
    "zwangs", "abend", "blank", "brust", "dahin", "davon", "drauf", "drein", "durch", "einig", "empor",
    "grund", "herum", "höher", "klein", "knapp", "krank", "krumm", "kugel", "näher", "neben", "offen",
    "preis", "rüber", "ruhig", "statt", "still", "übrig", "umher", "unter", "voran", "zweck", "acht", "drei",
    "fehl", "feil", "fort", "frei", "groß", "hand", "hart", "heim", "hier", "hoch", "klar", "lahm", "miss",
    "nach", "nahe", "quer", "rauf", "raus", "rein", "rück", "satt", "stoß", "teil", "über", "voll", "wach",
    "wahr", "warm", "wert", "wohl", "auf", "aus", "bei", "ehe", "ein", "eis", "end", "her", "hin", "los",
    "maß", "mit", "out", "ran", "rum", "tot", "vor", "weg", "weh", "ab", "an", "da", "um", "zu",
    NULL};

static const char *const inseparable_prefixes[] = {
    "be", "emp", "ent", "er", "hinter", "miss", "un", "ver", "zer",
    NULL};

static const char *const verb_prefixes_regex[] = {
    "gegeneinander", "durcheinander", "nebeneinander", "übereinander", "aufeinander", "auseinander",
    "beieinander", "aneinander", "ineinander", "zueinander", "gegenüber", "beisammen", "gegenüber",
    "hernieder", "rückwärts", "wiederauf", "wiederein", "wiederher", "zufrieden", "zwangsvor", "entgegen",
    "hinunter", "abhanden", "aufrecht", "aufwärts", "auswärts", "beiseite", "danieder", "drauflos",
    "einwärts", "herunter", "hindurch", "verrückt", "vorwärts", "zunichte", "zusammen", "zwangsum",
    "zwischen", "abseits", "abwärts", "entlang", "hinfort", "ähnlich", "daneben", "general", "herüber",
    "hierher", "hierhin", "hinüber", "schwarz", "trocken", "überein", "vorlieb", "vorüber", "wichtig",
    "zurecht", "zuwider", "hinweg", "hinter", "allein", "besser", "daheim", "doppel", "feinst", "fertig",
    "herauf", "heraus", "herbei", "hinauf", "hinaus", "hinein", "kaputt", "kennen", "kürzer", "mittag",
    "nieder", "runter", "sicher", "sitzen", "voraus", "vorbei", "vorweg", "weiter", "wieder", "zugute",
    "zurück", "zwangs", "abend", "blank", "brust", "dahin", "davon", "drauf", "drein", "durch", "einig",
    "empor", "grund", "herum", "höher", "klein", "knapp", "krank", "krumm", "kugel", "näher", "neben",
    "offen", "preis", "rüber", "ruhig", "statt", "still", "übrig", "umher", "unter", "voran", "zweck", "miss",
    "acht", "drei", "fehl", "feil", "fort", "frei", "groß", "hand", "hart", "heim", "hier", "hoch", "klar",
    "lahm", "miss", "nach", "nahe", "quer", "rauf", "raus", "rein", "rück", "satt", "stoß", "teil", "über",
    "voll", "wach", "wahr", "warm", "wert", "wohl", "emp", "ent", "ver", "zer", "auf", "aus", "bei", "ehe",
    "ein", "eis", "end", "her", "hin", "los", "maß", "mit", "not", "out", "ran", "rum", "tot", "vor", "weg",
    "weh", "be", "er", "un", "ab", "an", "da", "um", "zu",
    NULL};

static const char *const verb_prefixes[] = {
    "gegeneinander", "durcheinander", "nebeneinander", "übereinander", "aufeinander", "auseinander",
    "beieinander", "aneinander", "ineinander", "zueinander", "gegenüber", "beisammen", "gegenüber",
    "hernieder", "rückwärts", "wiederauf", "wiederein", "wiederher", "zufrieden", "zwangsvor", "entgegen",
    "hinunter", "abhanden", "aufrecht", "aufwärts", "auswärts", "beiseite", "danieder", "drauflos",
    "einwärts", "herunter", "hindurch", "verrückt", "vorwärts", "zunichte", "zusammen", "zwangsum",
    "zwischen", "abseits", "abwärts", "entlang", "hinfort", "ähnlich", "daneben", "general", "herüber",
    "hierher", "hierhin", "hinüber", "schwarz", "trocken", "überein", "vorlieb", "vorüber", "wichtig",
    "zurecht", "zuwider", "hinweg", "hinter", "allein", "besser", "daheim", "doppel", "feinst", "fertig",
    "herauf", "heraus", "herbei", "hinauf", "hinaus", "hinein", "kaputt", "kennen", "kürzer", "mittag",
    "nieder", "runter", "sicher", "sitzen", "voraus", "vorbei", "vorweg", "weiter", "wieder", "zugute",
    "zurück", "zwangs", "abend", "blank", "brust", "dahin", "davon", "drauf", "drein", "durch", "einig",
    "empor", "grund", "herum", "höher", "klein", "knapp", "krank", "krumm", "kugel", "näher", "neben",
    "offen", "preis", "rüber", "ruhig", "statt", "still", "übrig", "umher", "unter", "voran", "zweck", "miss",
    "acht", "drei", "fehl", "feil", "fort", "frei", "groß", "hand", "hart", "heim", "hier", "hoch", "klar",
    "lahm", "miss", "nach", "nahe", "quer", "rauf", "raus", "rein", "rück", "satt", "stoß", "teil", "über",
    "voll", "wach", "wahr", "warm", "wert", "wohl", "emp", "ent", "ver", "zer", "auf", "aus", "bei", "ehe",
    "ein", "eis", "end", "her", "hin", "los", "maß", "mit", "out", "ran", "rum", "tot", "vor", "weg", "weh",
    "be", "er", "un", "ab", "an", "da", "um", "zu",
    NULL};

static const char *const participle_like_present[] = {
    "blasen", "fahren", "fallen", "fangen", "fressen", "geben", "halten", "kommen", "laden", "lassen",
    "laufen", "lesen", "messen", "raten", "schlafen", "schlagen", "sehen", "tragen", "treten",
    NULL};

static const char *const participle_like_past[] = {
    "bieten", "bleiben", "fliegen", "fließen", "heben", "leiden", "meiden", "scheiden", "schließen",
    "schreiben", "stehen", "steigen", "streiten", "treiben", "weisen", "ziehen",
    NULL};

static const char *const not_a_verb[] = {
    "angebot", "anteil", "aufenthalt", "ausdruck", "auswärtsspiel", "beispiel", "bereich", "besondere",
    "daring", "einfach", "einfachst", "endkasten", "freibetrag", "grautöne", "grüntöne", "großherzöge",
    "großteil", "hochhaus", "klarerweise", "maßnahme", "mitglieder", "nachricht", "nebenfach", "niederlage",
    "nothing", "notscheid", "preisver", "reinweiß", "schwarzweiß", "schwarzgrau", "schwarzgrün",
    "schwarztöne", "unbesiegt", "unmenge", "unrat", "unver", "verrückterweise", "versonnen", "vorlieb",
    "vorteil", "warmweiß", "wohldefiniert", "wohlergehen", "wohlgemerkt", "zuende", "zuhause", "zumal",
    "zuver", "darauf", "einmal", "kleinkram", "hochsicher", "ehering", "freitag", "großmeister", "handwerk",
    "herpes", "nachfolger",
    NULL};

static const char *const participle_tags_e[] = {
    "AKK:PLU:FEM:GRU:SOL:VER", "AKK:PLU:MAS:GRU:SOL:VER", "AKK:PLU:NEU:GRU:SOL:VER",
    "AKK:SIN:FEM:GRU:DEF:VER", "AKK:SIN:FEM:GRU:IND:VER", "AKK:SIN:FEM:GRU:SOL:VER",
    "AKK:SIN:NEU:GRU:DEF:VER", "NOM:PLU:FEM:GRU:SOL:VER", "NOM:PLU:MAS:GRU:SOL:VER",
    "NOM:PLU:NEU:GRU:SOL:VER", "NOM:SIN:FEM:GRU:DEF:VER", "NOM:SIN:FEM:GRU:IND:VER",
    "NOM:SIN:FEM:GRU:SOL:VER", "NOM:SIN:MAS:GRU:DEF:VER", "NOM:SIN:NEU:GRU:DEF:VER",
    NULL};

static const char *const participle_tags_em[] = {
    "DAT:SIN:MAS:GRU:SOL:VER", "DAT:SIN:NEU:GRU:SOL:VER",
    NULL};

static const char *const participle_tags_en[] = {
    "AKK:PLU:FEM:GRU:DEF:VER", "AKK:PLU:FEM:GRU:IND:VER", "AKK:PLU:MAS:GRU:DEF:VER",
    "AKK:PLU:MAS:GRU:IND:VER", "AKK:PLU:NEU:GRU:DEF:VER", "AKK:PLU:NEU:GRU:IND:VER",
    "AKK:SIN:MAS:GRU:DEF:VER", "AKK:SIN:MAS:GRU:IND:VER", "AKK:SIN:MAS:GRU:SOL:VER",
    "DAT:PLU:FEM:GRU:DEF:VER", "DAT:PLU:FEM:GRU:IND:VER", "DAT:PLU:FEM:GRU:SOL:VER",
    "DAT:PLU:MAS:GRU:DEF:VER", "DAT:PLU:MAS:GRU:IND:VER", "DAT:PLU:MAS:GRU:SOL:VER",
    "DAT:PLU:NEU:GRU:DEF:VER", "DAT:PLU:NEU:GRU:IND:VER", "DAT:PLU:NEU:GRU:SOL:VER",
    "DAT:SIN:FEM:GRU:DEF:VER", "DAT:SIN:FEM:GRU:IND:VER", "DAT:SIN:MAS:GRU:DEF:VER",
    "DAT:SIN:MAS:GRU:IND:VER", "DAT:SIN:NEU:GRU:DEF:VER", "DAT:SIN:NEU:GRU:IND:VER",
    "GEN:PLU:FEM:GRU:DEF:VER", "GEN:PLU:FEM:GRU:IND:VER", "GEN:PLU:MAS:GRU:DEF:VER",
    "GEN:PLU:MAS:GRU:IND:VER", "GEN:PLU:NEU:GRU:DEF:VER", "GEN:PLU:NEU:GRU:IND:VER",
    "GEN:SIN:FEM:GRU:DEF:VER", "GEN:SIN:FEM:GRU:IND:VER", "GEN:SIN:MAS:GRU:DEF:VER",
    "GEN:SIN:MAS:GRU:IND:VER", "GEN:SIN:MAS:GRU:SOL:VER", "GEN:SIN:NEU:GRU:DEF:VER",
    "GEN:SIN:NEU:GRU:IND:VER", "GEN:SIN:NEU:GRU:SOL:VER", "NOM:PLU:FEM:GRU:DEF:VER",
    "NOM:PLU:FEM:GRU:IND:VER", "NOM:PLU:MAS:GRU:DEF:VER", "NOM:PLU:MAS:GRU:IND:VER",
    "NOM:PLU:NEU:GRU:DEF:VER", "NOM:PLU:NEU:GRU:IND:VER",
    NULL};

static const char *const participle_tags_er[] = {
    "DAT:SIN:FEM:GRU:SOL:VER", "GEN:PLU:FEM:GRU:SOL:VER", "GEN:PLU:MAS:GRU:SOL:VER",
    "GEN:PLU:NEU:GRU:SOL:VER", "GEN:SIN:FEM:GRU:SOL:VER", "NOM:SIN:MAS:GRU:IND:VER",
    "NOM:SIN:MAS:GRU:SOL:VER", "DAT:SIN:FEM:GRU:SOL:VER", "GEN:PLU:FEM:GRU:SOL:VER",
    "GEN:PLU:MAS:GRU:SOL:VER", "GEN:PLU:NEU:GRU:SOL:VER", "GEN:SIN:FEM:GRU:SOL:VER",
    "NOM:SIN:MAS:GRU:IND:VER", "NOM:SIN:MAS:GRU:SOL:VER",
    NULL};

static const char *const participle_tags_es[] = {
    "AKK:SIN:NEU:GRU:IND:VER", "AKK:SIN:NEU:GRU:SOL:VER", "NOM:SIN:NEU:GRU:IND:VER",
    "NOM:SIN:NEU:GRU:SOL:VER",
    NULL};

static const char *const weise_tags[] = {
    "ADJ:AKK:PLU:FEM:GRU:SOL", "ADJ:AKK:PLU:MAS:GRU:SOL", "ADJ:AKK:PLU:NEU:GRU:SOL",
    "ADJ:AKK:SIN:FEM:GRU:DEF", "ADJ:AKK:SIN:FEM:GRU:IND", "ADJ:AKK:SIN:FEM:GRU:SOL",
    "ADJ:AKK:SIN:NEU:GRU:DEF", "ADJ:NOM:PLU:FEM:GRU:SOL", "ADJ:NOM:PLU:MAS:GRU:SOL",
    "ADJ:NOM:PLU:NEU:GRU:SOL", "ADJ:NOM:SIN:FEM:GRU:DEF", "ADJ:NOM:SIN:FEM:GRU:IND",
    "ADJ:NOM:SIN:FEM:GRU:SOL", "ADJ:NOM:SIN:MAS:GRU:DEF", "ADJ:NOM:SIN:NEU:GRU:DEF", "ADJ:PRD:GRU",
    NULL};

static const char *const compound_first_parts[] = {
    "ab", "abend", "abhanden", "acht", "ähnlich", "allein", "an", "auf", "aufeinander", "aufrecht",
    "aufwärts", "aus", "auseinander", "auswärts", "bei", "beieinander", "beisammen", "beiseite", "besser",
    "blank", "brust", "da", "daheim", "dahin", "daneben", "danieder", "davon", "doppel", "drauflos", "drei",
    "drein", "durch", "durcheinander", "ehe", "ein", "einig", "einwärts", "eis", "empor", "end", "fehl",
    "feil", "feinst", "fort", "frei", "gegenüber", "general", "groß", "grund", "hand", "hart", "heim", "her",
    "herauf", "heraus", "herbei", "hernieder", "herüber", "herum", "herunter", "hier", "hierher", "hierhin",
    "hin", "hinauf", "hinaus", "hindurch", "hinein", "hinüber", "hoch", "höher", "ineinander", "kaputt",
    "kennen", "klar", "klein", "knapp", "krank", "krumm", "kugel", "kürzer", "lahm", "los", "maß", "miss",
    "mit", "mittag", "nach", "nahe", "näher", "neben", "nebeneinander", "nieder", "offen", "out", "preis",
    "quer", "ran", "rauf", "raus", "rein", "rüber", "rück", "rückwärts", "ruhig", "rum", "runter", "satt",
    "schwarz", "sicher", "sitzen", "statt", "still", "stoß", "teil", "tot", "trocken", "über", "überein",
    "übereinander", "übrig", "um", "umher", "unter", "verrückt", "voll", "vor", "voran", "voraus", "vorbei",
    "vorlieb", "vorüber", "vorwärts", "vorweg", "wach", "wahr", "warm", "weg", "weh", "weiter", "wert",
    "wichtig", "wieder", "wiederauf", "wiederein", "wiederher", "wohl", "zu", "zueinander", "zufrieden",
    "zugute", "zunichte", "zurecht", "zurück", "zusammen", "zuwider", "zwangs", "zwangsum", "zwangsvor",
    "zweck", "zwischen",
    NULL};

static const char *const adjective_tags[] = {
    "ADJ:PRD:GRU",
    NULL};

static const char *const adjective_tags_e[] = {
    "ADJ:AKK:PLU:FEM:GRU:SOL", "ADJ:AKK:PLU:MAS:GRU:SOL", "ADJ:AKK:PLU:NEU:GRU:SOL",
    "ADJ:AKK:SIN:FEM:GRU:DEF", "ADJ:AKK:SIN:FEM:GRU:IND", "ADJ:AKK:SIN:FEM:GRU:SOL",
    "ADJ:AKK:SIN:NEU:GRU:DEF", "ADJ:NOM:PLU:FEM:GRU:SOL", "ADJ:NOM:PLU:MAS:GRU:SOL",
    "ADJ:NOM:PLU:NEU:GRU:SOL", "ADJ:NOM:SIN:FEM:GRU:DEF", "ADJ:NOM:SIN:FEM:GRU:IND",
    "ADJ:NOM:SIN:FEM:GRU:SOL", "ADJ:NOM:SIN:MAS:GRU:DEF", "ADJ:NOM:SIN:NEU:GRU:DEF",
    NULL};

static const char *const adjective_tags_en[] = {
    "ADJ:AKK:PLU:FEM:GRU:DEF", "ADJ:AKK:PLU:FEM:GRU:IND", "ADJ:AKK:PLU:MAS:GRU:DEF",
    "ADJ:AKK:PLU:MAS:GRU:IND", "ADJ:AKK:PLU:NEU:GRU:DEF", "ADJ:AKK:PLU:NEU:GRU:IND",
    "ADJ:AKK:SIN:MAS:GRU:DEF", "ADJ:AKK:SIN:MAS:GRU:IND", "ADJ:AKK:SIN:MAS:GRU:SOL",
    "ADJ:DAT:PLU:FEM:GRU:DEF", "ADJ:DAT:PLU:FEM:GRU:IND", "ADJ:DAT:PLU:FEM:GRU:SOL",
    "ADJ:DAT:PLU:MAS:GRU:DEF", "ADJ:DAT:PLU:MAS:GRU:IND", "ADJ:DAT:PLU:MAS:GRU:SOL",
    "ADJ:DAT:PLU:NEU:GRU:DEF", "ADJ:DAT:PLU:NEU:GRU:IND", "ADJ:DAT:PLU:NEU:GRU:SOL",
    "ADJ:DAT:SIN:FEM:GRU:DEF", "ADJ:DAT:SIN:FEM:GRU:IND", "ADJ:DAT:SIN:MAS:GRU:DEF",
    "ADJ:DAT:SIN:MAS:GRU:IND", "ADJ:DAT:SIN:NEU:GRU:DEF", "ADJ:DAT:SIN:NEU:GRU:IND",
    "ADJ:GEN:PLU:FEM:GRU:DEF", "ADJ:GEN:PLU:FEM:GRU:IND", "ADJ:GEN:PLU:MAS:GRU:DEF",
    "ADJ:GEN:PLU:MAS:GRU:IND", "ADJ:GEN:PLU:NEU:GRU:DEF", "ADJ:GEN:PLU:NEU:GRU:IND",
    "ADJ:GEN:SIN:FEM:GRU:DEF", "ADJ:GEN:SIN:FEM:GRU:IND", "ADJ:GEN:SIN:MAS:GRU:DEF",
    "ADJ:GEN:SIN:MAS:GRU:IND", "ADJ:GEN:SIN:MAS:GRU:SOL", "ADJ:GEN:SIN:NEU:GRU:DEF",
    "ADJ:GEN:SIN:NEU:GRU:IND", "ADJ:GEN:SIN:NEU:GRU:SOL", "ADJ:NOM:PLU:FEM:GRU:DEF",
    "ADJ:NOM:PLU:FEM:GRU:IND", "ADJ:NOM:PLU:MAS:GRU:DEF", "ADJ:NOM:PLU:MAS:GRU:IND",
    "ADJ:NOM:PLU:NEU:GRU:DEF", "ADJ:NOM:PLU:NEU:GRU:IND",
    NULL};

static const char *const adjective_tags_er[] = {
    "ADJ:DAT:SIN:FEM:GRU:SOL", "ADJ:GEN:PLU:FEM:GRU:SOL", "ADJ:GEN:PLU:MAS:GRU:SOL",
    "ADJ:GEN:PLU:NEU:GRU:SOL", "ADJ:GEN:SIN:FEM:GRU:SOL", "ADJ:NOM:SIN:MAS:GRU:IND",
    "ADJ:NOM:SIN:MAS:GRU:SOL",
    NULL};

static const char *const adjective_tags_em[] = {
    "ADJ:DAT:SIN:MAS:GRU:SOL", "ADJ:DAT:SIN:NEU:GRU:SOL",
    NULL};

static const char *const adjective_tags_es[] = {
    "ADJ:AKK:SIN:NEU:GRU:IND", "ADJ:AKK:SIN:NEU:GRU:SOL", "ADJ:NOM:SIN:NEU:GRU:IND",
    "ADJ:NOM:SIN:NEU:GRU:SOL",
    NULL};

