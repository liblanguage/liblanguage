/* Additions of GermanCompoundTokenizer to the jWordSplitter dictionary. */

static const char *const extra_words[] = {
    "influencer", "katheterisierung", "rücklass", "abdichtung", "laptop", "verschattung", "paradeiser",
    "einreichung", "bestatter", "divergenz", "schrumpf", "degustation", "schaft", "abstreifer", "aufputz",
    "glühwürmchen", "aufwertung", "einhausung", "lackier", "zarge", "pluralisierung", "schanzen", "abscheide",
    "rangier", "temporal", "kartonage", "kartonagen", "rebellion", "binokular", "umverlegung", "umhausung",
    "überholung", "chloroplasten", "nachrangigkeit", "spital", "turnus", "teilnehmenden", "pensionisten",
    "graduierten", "beladung", "controller", "resilienz", "mitführ", "trauma", "abtau", "normung",
    "mikroskopie", "bitumen", "erfolglosigkeit", "pneumatik", "anlasser", "allozierung", "alphabetisierung",
    "aktuator", "akademisierung", "allergiker", "queer", "filament", "querung", "curling", "opioid",
    "booster", "schmuse", "thrombozyten", "dysfunktion", "storchen", "nasch", "esperanto", "passivierung",
    "radikalisierung", "erleuchtung", "verwalter", "verbiss", "ausleih", "rutsch", "kufen", "entferner",
    "debitoren", "terrakotta", "graffiti", "auffahr", "anmutung", "kritzel", "salami", "eukalyptus",
    "kreativ", "hochvolt", "trading", "extraktion", "verstetigung", "diagonal", "margen", "synonym",
    "aufbringung", "robustheit", "nachuntersuchung", "erstkommunion", "hauptstadt", "neustart",
    "polarisierung", "vollstreckbarkeit", "vollziehung", "kasko", "blitzableiter", "abschattungen",
    "kuscheltier", "gastro", "hortensien",
    NULL};

/* Exceptions: "|" marks the split points. */
static const char *const extra_exceptions[] = {
    "Absolventen", "Acetat", "Alkohol|abstinenz", "Androgen", "Auberginen", "Auckland", "Boston",
    "Brandenburg", "Broadcast", "Buchsbaum", "Chiemsee", "Coffein", "Drohnen", "Eiben", "Eingroschen",
    "Einkomponenten", "Elster", "Engineering", "Factoring", "Flexo|druck", "Graviton", "Göttinnen",
    "Hallesche", "Hinspiel", "Homogen", "Kolleggen", "Karstadt", "Kartier", "Kaukasus", "Knoblauch",
    "Kollagen", "Kommerz", "Mentoring", "Monarchen", "Oligarchen", "Optimal", "Saunieren", "Schiessen",
    "Spielgeleier", "Halleschen", "Reinigungs|tab", "Reinigungs|tabs", "Tausch|werte", "Tausch|wertes",
    "Kinder|spielen", "Buchhaltungs|trick", "Buchhaltungs|tricks", "Haushalts|trick", "Haushalts|tricks",
    "Verkaufs|trick", "Verkaufs|tricks", "Ablenkungs|trick", "Ablenkungs|tricks", "Manipulations|trick",
    "Manipulations|tricks", "Erziehungs|trick", "Erziehungs|tricks", "Messe|tage", "Messe|tagen",
    "karamelligen", "Häkel|nadel", "Häkel|nadeln", "Freiberg", "Abtestat", "Abtestaten", "Freibergs",
    "Kreuzberg", "Kreuzbergs", "Digitalisierung", "Abtrocknung", "Erlösung", "Feuerung", "Aktivierung",
    "Protokollierung", "Budgetierung", "Faltung", "Anhäufung", "Aufkohlung", "Festigung", "Allerheiligen",
    "Drucker|pressen", "Habitat", "Augarten", "Auszeit", "Bewegt|bild", "Bigband", "Bisexuelle",
    "Bisexuellen", "Bunsenbrenner", "Carbon", "Carsharing", "Castor", "Catering", "Cholesterin", "Damast",
    "Dispositiv", "Emittent", "Emittenten", "Express", "Fairness", "Fiberglas", "Globus", "Göttinnen",
    "Illustration", "Muttertag", "Muttertags", "Patriarchen", "Phosgen", "Vatertag", "Vatertags", "Vaterland",
    "Vaterlands", "Wehrmacht", "Wehrmachts",
    NULL};
