#include "core/internal.h"
#include "core/utf8.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* AbstractUnitConversionRule: METRIC_UNITS_EN_US, METRIC_UNITS_EN_IMPERIAL and
 * UNIDADES_METRICAS. */

typedef enum {
    DIM_MASS,
    DIM_LENGTH,
    DIM_AREA,
    DIM_VOLUME,
    DIM_TEMP,
    DIM_SPEED
} unit_dim;

typedef struct {
    unit_dim dim;
    double factor;        /* effective factor to base unit */
    double parent_factor; /* base constant (for Unit.equals semantics) */
    double multiplier;    /* factor passed to addUnit */
    int temp_kind;        /* 0 = Celsius, 1 = Fahrenheit */
    char **symbols;
    size_t n_symbols, cap_symbols;
} unit_entry;

typedef struct {
    ll_regex *re;
    unit_entry *unit;
} unit_pattern;

typedef struct {
    char decimal, grouping;
    const char *approx; /* prefix of rounded values */
    const char *suggestion, *short_suggestion;
    const char *check, *short_check;
    const char *check_unknown, *short_check_unknown;
    const char *mismatch, *short_mismatch;
} units_locale;

static const units_locale LOCALE_EN = {
    '.', ',', "ca. ",
    "Writing for an international audience? Consider adding the metric equivalent.",
    "Add metric equivalent?",
    "This unit conversion doesn't seem right. Do you want to correct it automatically?",
    "Incorrect unit conversion. Correct it?",
    "This unit conversion doesn't seem right, unable to recognize the used unit.",
    "Unknown unit used in conversion.",
    "These units don't seem to be compatible.",
    "Units incompatible."};

/* PortugueseUnitConversionRule uses the German number format. */
static const units_locale LOCALE_PT = {
    ',', '.', "aprox. ",
    "Deseja adicionar automaticamente uma conversão ao sistema métrico?",
    "Adicionar conversão ao sistema métrico?",
    "Esta conversão não parece estar precisa. Gostaria de corrigi-la?",
    "Conversão incorreta. Corrigir?",
    "A unidade usada nesta conversão não foi reconhecida.",
    "Unidade desconhecida.",
    "Estas unidades de medida não são compatíveis.",
    "Unidade incompatível."};

static const units_locale LOCALE_DE = {
    ',', '.', "ca. ",
    "Wollen Sie eine Umwandlung ins metrische System automatisch hinzufügen?",
    "Metrisches Äquivalent hinzufügen?",
    "Diese Umrechnung scheint falsch zu sein. Wollen Sie sie automatisch korrigieren lassen?",
    "Falsche Umrechnung. Automatisch korrigieren?",
    "Die in dieser Umrechnung verwendete Einheit wurde nicht erkannt.",
    "Unbekannte Einheit.",
    "Diese Einheiten sind nicht kompatibel.",
    "Inkompatible Einheiten."};

typedef struct {
    ll_regex_pool pool;
    unit_entry **units;
    size_t n_units, cap_units;
    unit_entry **metric_units;
    size_t n_metric_units, cap_metric_units;
    unit_pattern *patterns;
    size_t n_patterns, cap_patterns;
    ll_regex *converted_re;
    ll_regex *special_re1;
    ll_regex *special_re2;
    ll_regex *anti_res[6];
    size_t n_anti;
    const units_locale *locale;
} units_data;

static void units_data_free(void *p) {
    units_data *d = (units_data *)p;
    if (!d) return;
    for (size_t i = 0; i < d->n_units; i++) {
        unit_entry *u = d->units[i];
        if (!u) continue;
        for (size_t k = 0; k < u->n_symbols; k++) free(u->symbols[k]);
        free(u->symbols);
        free(u);
    }
    free(d->units);
    free(d->metric_units);
    free(d->patterns);
    ll_regex_pool_free(&d->pool);
    free(d);
}

static int unit_equal(const unit_entry *a, const unit_entry *b) {
    if (a->dim != b->dim) return 0;
    if (a->dim == DIM_TEMP) return a->temp_kind == b->temp_kind;
    double s1 = fabs(a->parent_factor), s2 = fabs(b->parent_factor);
    if (s1 < 1.0) s1 = 1.0;
    if (s2 < 1.0) s2 = 1.0;
    if (fabs(a->parent_factor - b->parent_factor) > 1e-12 * (s1 > s2 ? s1 : s2)) return 0;
    double m1 = fabs(a->multiplier), m2 = fabs(b->multiplier);
    if (m1 < 1.0) m1 = 1.0;
    if (m2 < 1.0) m2 = 1.0;
    return fabs(a->multiplier - b->multiplier) <= 1e-12 * (m1 > m2 ? m1 : m2);
}

static int unit_in_metric_list(units_data *d, const unit_entry *u) {
    for (size_t i = 0; i < d->n_metric_units; i++)
        if (unit_equal(d->metric_units[i], u)) return 1;
    return 0;
}

static int unit_compatible(const unit_entry *a, const unit_entry *b) {
    if (a->dim != b->dim) return 0;
    if (a->dim == DIM_TEMP) return 1;
    return 1;
}

static double unit_convert_value(double v, const unit_entry *from, const unit_entry *to) {
    if (from->dim == DIM_TEMP) {
        if (from->temp_kind == to->temp_kind) return v;
        if (from->temp_kind == 1) return (v - 32.0) * 5.0 / 9.0;
        return v * 9.0 / 5.0 + 32.0;
    }
    return v * from->factor / to->factor;
}

static unit_entry *units_find_or_create(units_data *d, unit_dim dim, double parent_factor,
                                        double multiplier, double factor, int temp_kind) {
    for (size_t i = 0; i < d->n_units; i++) {
        unit_entry *u = d->units[i];
        if (u->dim != dim) continue;
        if (dim == DIM_TEMP) {
            if (u->temp_kind == temp_kind) return u;
        } else {
            double s1 = fabs(u->parent_factor), s2 = fabs(parent_factor);
            if (s1 < 1.0) s1 = 1.0;
            if (s2 < 1.0) s2 = 1.0;
            double m1 = fabs(u->multiplier), m2 = fabs(multiplier);
            if (m1 < 1.0) m1 = 1.0;
            if (m2 < 1.0) m2 = 1.0;
            if (fabs(u->parent_factor - parent_factor) <= 1e-12 * (s1 > s2 ? s1 : s2) &&
                fabs(u->multiplier - multiplier) <= 1e-12 * (m1 > m2 ? m1 : m2))
                return u;
        }
    }
    unit_entry *u = (unit_entry *)calloc(1, sizeof(*u));
    if (!u) return NULL;
    u->dim = dim;
    u->factor = factor;
    u->parent_factor = parent_factor;
    u->multiplier = multiplier;
    u->temp_kind = temp_kind;
    if (d->n_units == d->cap_units) {
        size_t nc = d->cap_units ? d->cap_units * 2 : 32;
        unit_entry **ni = (unit_entry **)realloc(d->units, nc * sizeof(*ni));
        if (!ni) {
            free(u);
            return NULL;
        }
        d->units = ni;
        d->cap_units = nc;
    }
    d->units[d->n_units++] = u;
    return u;
}

static int unit_add_symbol(unit_entry *u, const char *symbol) {
    if (u->n_symbols == u->cap_symbols) {
        size_t nc = u->cap_symbols ? u->cap_symbols * 2 : 4;
        char **ni = (char **)realloc(u->symbols, nc * sizeof(*ni));
        if (!ni) return -1;
        u->symbols = ni;
        u->cap_symbols = nc;
    }
    u->symbols[u->n_symbols] = strdup(symbol);
    if (!u->symbols[u->n_symbols]) return -1;
    u->n_symbols++;
    return 0;
}

static int units_add(units_data *d, const char *pattern, unit_dim dim, double base_factor,
                     double factor, int temp_kind, const char *symbol, int metric) {
    double eff = dim == DIM_TEMP ? 0.0 : base_factor * factor;
    unit_entry *u = units_find_or_create(d, dim, base_factor, factor, eff, temp_kind);
    if (!u) return -1;
    if (unit_add_symbol(u, symbol) != 0) return -1;
    if (metric && !unit_in_metric_list(d, u)) {
        if (d->n_metric_units == d->cap_metric_units) {
            size_t nc = d->cap_metric_units ? d->cap_metric_units * 2 : 32;
            unit_entry **ni = (unit_entry **)realloc(d->metric_units, nc * sizeof(*ni));
            if (!ni) return -1;
            d->metric_units = ni;
            d->cap_metric_units = nc;
        }
        d->metric_units[d->n_metric_units++] = u;
    }
    /* Java's \b: unlike PCRE2's, "²" and "³" are not word characters. */
#define JAVA_WORD "[\\p{L}\\p{Nd}_]"
    char full[1024];
    snprintf(full, sizeof(full),
             "(-?(?<!" JAVA_WORD ")[0-9]{1,32}[0-9,.]{0,32})[\\s\\x{00A0}]{0,5}%s"
             "(?:(?<=" JAVA_WORD ")(?!" JAVA_WORD ")|(?<!" JAVA_WORD ")(?=" JAVA_WORD "))",
             pattern);
#undef JAVA_WORD
    ll_regex *re = NULL;
    char err[64];
    if (ll_regex_compile(&d->pool, full, 0, 0, &re, err, sizeof(err)) != 0 || !re) return -1;
    if (d->n_patterns == d->cap_patterns) {
        size_t nc = d->cap_patterns ? d->cap_patterns * 2 : 64;
        unit_pattern *ni = (unit_pattern *)realloc(d->patterns, nc * sizeof(*ni));
        if (!ni) return -1;
        d->patterns = ni;
        d->cap_patterns = nc;
    }
    d->patterns[d->n_patterns].re = re;
    d->patterns[d->n_patterns].unit = u;
    d->n_patterns++;
    return 0;
}

/* Unit constants */
#define KILOGRAM 1.0
#define POUND (0.45359237)
#define OUNCE (POUND / 12.0)
#define FEET (0.3048)
#define YARD (FEET * 3.0)
#define INCH (FEET / 12.0)
#define MILE (FEET * 5280.0)
#define LITRE 1.0
#define US_QUART (LITRE * 0.946352946)
#define US_GALLON (US_QUART * 4.0)
#define US_PINT (US_QUART / 2.0)
#define US_CUP (US_QUART / 4.0)
#define US_FL_OUNCE (US_QUART / 32.0)
#define IMP_PINT (LITRE * 0.5682612532)
#define IMP_QUART (IMP_PINT * 2.0)
#define IMP_GALLON (IMP_QUART * 4.0)
#define IMP_FL_OUNCE (IMP_PINT / 20.0)
#define KILOMETRE_PER_HOUR (1000.0 / 3600.0)
#define MILE_PER_HOUR (MILE / 3600.0)
#define SQUARE_METRE 1.0
#define CUBIC_METRE 1000.0

static int units_add_base(units_data *d) {
    if (units_add(d, "kg", DIM_MASS, KILOGRAM, 1e0, 0, "kg", 1) != 0) return -1;
    if (units_add(d, "g", DIM_MASS, KILOGRAM, 1e-3, 0, "g", 1) != 0) return -1;
    if (units_add(d, "t", DIM_MASS, KILOGRAM, 1e3, 0, "t", 1) != 0) return -1;
    if (units_add(d, "lb", DIM_MASS, POUND, 1, 0, "lb", 0) != 0) return -1;
    if (units_add(d, "mi", DIM_LENGTH, MILE, 1, 0, "mi", 0) != 0) return -1;
    if (units_add(d, "yd", DIM_LENGTH, YARD, 1, 0, "yd", 0) != 0) return -1;
    if (units_add(d, "(?:ft|\xE2\x80\xB2|')(?!(\\w|\\d))", DIM_LENGTH, FEET, 1, 0, "ft", 0) != 0)
        return -1;
    if (units_add(d, "(?:inch|\xE2\x80\xB3)(?!(\\w|\\d))", DIM_LENGTH, INCH, 1, 0, "inch", 0) != 0)
        return -1;
    if (units_add(d, "(?:km/h|kmh)", DIM_SPEED, KILOMETRE_PER_HOUR, 1, 0, "km/h", 1) != 0)
        return -1;
    if (units_add(d, "(?:mph)", DIM_SPEED, MILE_PER_HOUR, 1, 0, "mph", 0) != 0) return -1;
    if (units_add(d, "km", DIM_LENGTH, 1.0, 1e3, 0, "km", 1) != 0) return -1;
    if (units_add(d, "m", DIM_LENGTH, 1.0, 1e0, 0, "m", 1) != 0) return -1;
    if (units_add(d, "cm", DIM_LENGTH, 1.0, 1e-2, 0, "cm", 1) != 0) return -1;
    if (units_add(d, "mm", DIM_LENGTH, 1.0, 1e-3, 0, "mm", 1) != 0) return -1;
    if (units_add(d, "\xC2\xB5m", DIM_LENGTH, 1.0, 1e-6, 0, "\xC2\xB5m", 1) != 0) return -1;
    if (units_add(d, "nm", DIM_LENGTH, 1.0, 1e-9, 0, "nm", 1) != 0) return -1;
    if (units_add(d, "m(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1, 0, "m\xC2\xB2", 1) !=
        0)
        return -1;
    if (units_add(d, "ha", DIM_AREA, SQUARE_METRE, 1e4, 0, "ha", 1) != 0) return -1;
    if (units_add(d, "a", DIM_AREA, SQUARE_METRE, 1e2, 0, "a", 1) != 0) return -1;
    if (units_add(d, "km(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1e6, 0, "km\xC2\xB2", 1) !=
        0)
        return -1;
    if (units_add(d, "cm(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1e-4, 0, "cm\xC2\xB2", 1) !=
        0)
        return -1;
    if (units_add(d, "mm(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1e-6, 0, "mm\xC2\xB2", 1) !=
        0)
        return -1;
    if (units_add(d, "\xC2\xB5m(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1e-12, 0,
                  "\xC2\xB5m\xC2\xB2", 1) != 0)
        return -1;
    if (units_add(d, "nm(?:\\^2|2|\xC2\xB2)", DIM_AREA, SQUARE_METRE, 1e-18, 0, "nm\xC2\xB2", 1) !=
        0)
        return -1;
    if (units_add(d, "(?:sq|square) (?:in(?:ch)?|inches)", DIM_AREA, INCH * INCH, 1, 0, "sq in",
                  0) != 0)
        return -1;
    if (units_add(d, "(?:inches|in|inch) (?:\\^2|2|\xC2\xB2)", DIM_AREA, INCH * INCH, 1, 0,
                  "in\xC2\xB2", 0) != 0)
        return -1;
    if (units_add(d, "(?:sq|square) (?:ft|feet|foot)", DIM_AREA, FEET * FEET, 1, 0, "sq ft", 0) != 0)
        return -1;
    if (units_add(d, "sf", DIM_AREA, FEET * FEET, 1, 0, "sf", 0) != 0) return -1;
    if (units_add(d, "ft(?:\\^2|2|\xC2\xB2)", DIM_AREA, FEET * FEET, 1, 0, "ft\xC2\xB2", 0) != 0)
        return -1;
    if (units_add(d, "(?:sq|square) (?:yds?|yards?)", DIM_AREA, YARD * YARD, 1, 0, "sq yd", 0) != 0)
        return -1;
    if (units_add(d, "(?:yards?|yds?)(?:\\^2|2|\xC2\xB2)", DIM_AREA, YARD * YARD, 1, 0,
                  "yd\xC2\xB2", 0) != 0)
        return -1;
    if (units_add(d, "m(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1, 0, "m\xC2\xB3", 1) != 0)
        return -1;
    if (units_add(d, "km(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1e9, 0, "km\xC2\xB3", 1) !=
        0)
        return -1;
    if (units_add(d, "cm(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1e-6, 0, "cm\xC2\xB3", 1) !=
        0)
        return -1;
    if (units_add(d, "mm(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1e-9, 0, "mm\xC2\xB3", 1) !=
        0)
        return -1;
    if (units_add(d, "\xC2\xB5m(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1e-18, 0,
                  "\xC2\xB5m\xC2\xB3", 1) != 0)
        return -1;
    if (units_add(d, "nm(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, CUBIC_METRE, 1e-27, 0, "nm\xC2\xB3", 1) !=
        0)
        return -1;
    if (units_add(d, "(?:cubic|cu) (?:feet|ft|foot)", DIM_VOLUME, FEET * FEET * FEET, 1, 0,
                  "cubic feet", 0) != 0)
        return -1;
    if (units_add(d, "(?:feet|ft|foot)(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, FEET * FEET * FEET, 1, 0,
                  "ft\xC2\xB3", 0) != 0)
        return -1;
    if (units_add(d, "(?:cubic|cu) (?:inch|in|inches)", DIM_VOLUME, INCH * INCH * INCH, 1, 0,
                  "cubic inch", 0) != 0)
        return -1;
    if (units_add(d, "(?:inch|in)(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, INCH * INCH * INCH, 1, 0,
                  "inch\xC2\xB3", 0) != 0)
        return -1;
    if (units_add(d, "(?:cubic|cu) (?:yards?|yds?)", DIM_VOLUME, YARD * YARD * YARD, 1, 0,
                  "cubic yard", 0) != 0)
        return -1;
    if (units_add(d, "(?:yard|yd)(?:\\^3|3|\xC2\xB3)", DIM_VOLUME, YARD * YARD * YARD, 1, 0,
                  "yard\xC2\xB3", 0) != 0)
        return -1;
    if (units_add(d, "l", DIM_VOLUME, LITRE, 1, 0, "l", 1) != 0) return -1;
    if (units_add(d, "ml", DIM_VOLUME, LITRE, 1e-3, 0, "ml", 1) != 0) return -1;
    if (units_add(d, "\xC2\xB0" "F", DIM_TEMP, 0, 1, 1, "\xC2\xB0" "F", 0) != 0) return -1;
    if (units_add(d, "\xC2\xB0" "C", DIM_TEMP, 0, 1, 0, "\xC2\xB0" "C", 1) != 0) return -1;
    return 0;
}

static int units_add_general(units_data *d) {
    if (units_add(d, "miles per hour", DIM_SPEED, MILE_PER_HOUR, 1, 0, "miles per hour", 0) != 0)
        return -1;
    if (units_add(d, "kilograms?", DIM_MASS, KILOGRAM, 1e0, 0, "kilogram", 1) != 0) return -1;
    if (units_add(d, "grams?", DIM_MASS, KILOGRAM, 1e-3, 0, "gram", 1) != 0) return -1;
    if (units_add(d, "tons?", DIM_MASS, KILOGRAM, 1e3, 0, "ton", 1) != 0) return -1;
    if (units_add(d, "pounds?", DIM_MASS, POUND, 1, 0, "pounds", 0) != 0) return -1;
    if (units_add(d, "ounces?", DIM_MASS, OUNCE, 1, 0, "ounces", 0) != 0) return -1;
    if (units_add(d, "feet", DIM_LENGTH, FEET, 1, 0, "feet", 0) != 0) return -1;
    if (units_add(d, "miles?", DIM_LENGTH, MILE, 1, 0, "miles", 0) != 0) return -1;
    if (units_add(d, "yards?", DIM_LENGTH, YARD, 1, 0, "yards", 0) != 0) return -1;
    if (units_add(d, "inch(es)?", DIM_LENGTH, INCH, 1, 0, "inches", 0) != 0) return -1;
    if (units_add(d, "(?:degrees?)? Fahrenheit", DIM_TEMP, 0, 1, 1, "degree Fahrenheit", 0) != 0)
        return -1;
    if (units_add(d, "(?:degrees?)? Celsius", DIM_TEMP, 0, 1, 0, "degree Celsius", 1) != 0)
        return -1;
    return 0;
}

static int units_add_us(units_data *d) {
    if (units_add(d, "(kilometre|kilometer)s? per hour", DIM_SPEED, KILOMETRE_PER_HOUR, 1, 0,
                  "kilometers per hour", 1) != 0)
        return -1;
    if (units_add(d, "kilomet(re|er)s?", DIM_LENGTH, 1.0, 1e3, 0, "kilometers", 1) != 0) return -1;
    if (units_add(d, "met(re|er)s?", DIM_LENGTH, 1.0, 1e0, 0, "meters", 1) != 0) return -1;
    if (units_add(d, "decimet(re|er)s?", DIM_LENGTH, 1.0, 1e-1, 0, "decimeters", 0) != 0) return -1;
    if (units_add(d, "centimet(re|er)s?", DIM_LENGTH, 1.0, 1e-2, 0, "centimeters", 1) != 0)
        return -1;
    if (units_add(d, "millimet(re|er)s?", DIM_LENGTH, 1.0, 1e-3, 0, "micrometers", 1) != 0)
        return -1;
    if (units_add(d, "micromet(re|er)s?", DIM_LENGTH, 1.0, 1e-6, 0, "micrometers", 1) != 0)
        return -1;
    if (units_add(d, "nanomet(re|er)s?", DIM_LENGTH, 1.0, 1e-9, 0, "nanometers", 1) != 0) return -1;
    if (units_add(d, "square met(re|er)s?", DIM_AREA, SQUARE_METRE, 1, 0, "square meters", 1) != 0)
        return -1;
    if (units_add(d, "square kilomet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e6, 0,
                  "square kilometers", 1) != 0)
        return -1;
    if (units_add(d, "square decimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-2, 0,
                  "square decimeters", 0) != 0)
        return -1;
    if (units_add(d, "square centimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-4, 0,
                  "square centimeters", 1) != 0)
        return -1;
    if (units_add(d, "square millimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-6, 0,
                  "square millimeters", 1) != 0)
        return -1;
    if (units_add(d, "square micromet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-12, 0,
                  "square micrometers", 1) != 0)
        return -1;
    if (units_add(d, "square nanomet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-18, 0,
                  "square nanometers", 1) != 0)
        return -1;
    if (units_add(d, "cubic met(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1, 0, "cubic meters", 1) != 0)
        return -1;
    if (units_add(d, "cubic kilomet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e9, 0, "cubic kilometers",
                  1) != 0)
        return -1;
    if (units_add(d, "cubic decimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-3, 0,
                  "cubic decimeters", 0) != 0)
        return -1;
    if (units_add(d, "cubic centimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-6, 0,
                  "cubic centimeters", 1) != 0)
        return -1;
    if (units_add(d, "cubic millimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-9, 0,
                  "cubic millimeters", 1) != 0)
        return -1;
    if (units_add(d, "cubic micromet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-18, 0,
                  "cubic micrometers", 1) != 0)
        return -1;
    if (units_add(d, "cubic nanomet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-27, 0,
                  "cubic nanometers", 1) != 0)
        return -1;
    if (units_add(d, "lit(re|er)s?", DIM_VOLUME, LITRE, 1, 0, "liters", 1) != 0) return -1;
    if (units_add(d, "millilit(re|er)s?", DIM_VOLUME, LITRE, 1e-3, 0, "milliliters", 1) != 0)
        return -1;
    if (units_add(d, "qt\\.", DIM_VOLUME, US_QUART, 1, 0, "qt.", 0) != 0) return -1;
    if (units_add(d, "gal", DIM_VOLUME, US_GALLON, 1, 0, "gal", 0) != 0) return -1;
    if (units_add(d, "pt", DIM_VOLUME, US_PINT, 1, 0, "pt", 0) != 0) return -1;
    if (units_add(d, "cup", DIM_VOLUME, US_CUP, 1, 0, "cups", 0) != 0) return -1;
    if (units_add(d, "(?:fl.? oz.?|oz. fl.)", DIM_VOLUME, US_FL_OUNCE, 1, 0, "fl oz", 0) != 0)
        return -1;
    if (units_add(d, "quarts?", DIM_VOLUME, US_QUART, 1, 0, "quarts", 0) != 0) return -1;
    if (units_add(d, "gallons?", DIM_VOLUME, US_GALLON, 1, 0, "gallons", 0) != 0) return -1;
    if (units_add(d, "pints?", DIM_VOLUME, US_PINT, 1, 0, "pints", 0) != 0) return -1;
    if (units_add(d, "cups?", DIM_VOLUME, US_CUP, 1, 0, "cups", 0) != 0) return -1;
    if (units_add(d, "(fluid )?ounces?", DIM_VOLUME, US_FL_OUNCE, 1, 0, "fluid ounces", 0) != 0)
        return -1;
    return 0;
}

static int units_add_imperial(units_data *d) {
    if (units_add(d, "(kilometre|kilometer)s? per hour", DIM_SPEED, KILOMETRE_PER_HOUR, 1, 0,
                  "kilometres per hour", 1) != 0)
        return -1;
    if (units_add(d, "kilomet(re|er)s?", DIM_LENGTH, 1.0, 1e3, 0, "kilometres", 1) != 0) return -1;
    if (units_add(d, "met(re|er)s?", DIM_LENGTH, 1.0, 1e0, 0, "metres", 1) != 0) return -1;
    if (units_add(d, "decimet(re|er)s?", DIM_LENGTH, 1.0, 1e-1, 0, "decimetres", 0) != 0) return -1;
    if (units_add(d, "centimet(re|er)s?", DIM_LENGTH, 1.0, 1e-2, 0, "centimetres", 1) != 0)
        return -1;
    if (units_add(d, "millimet(re|er)s?", DIM_LENGTH, 1.0, 1e-3, 0, "micrometres", 1) != 0)
        return -1;
    if (units_add(d, "micromet(re|er)s?", DIM_LENGTH, 1.0, 1e-6, 0, "micrometres", 1) != 0)
        return -1;
    if (units_add(d, "nanomet(re|er)s?", DIM_LENGTH, 1.0, 1e-9, 0, "nanometres", 1) != 0) return -1;
    if (units_add(d, "square met(re|er)s?", DIM_AREA, SQUARE_METRE, 1, 0, "square metres", 1) != 0)
        return -1;
    if (units_add(d, "square kilomet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e6, 0,
                  "square kilometres", 1) != 0)
        return -1;
    if (units_add(d, "square decimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-2, 0,
                  "square decimetres", 0) != 0)
        return -1;
    if (units_add(d, "square centimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-4, 0,
                  "square centimetres", 1) != 0)
        return -1;
    if (units_add(d, "square millimet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-6, 0,
                  "square millimetres", 1) != 0)
        return -1;
    if (units_add(d, "square micromet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-12, 0,
                  "square micrometres", 1) != 0)
        return -1;
    if (units_add(d, "square nanomet(re|er)s?", DIM_AREA, SQUARE_METRE, 1e-18, 0,
                  "square nanometres", 1) != 0)
        return -1;
    if (units_add(d, "cubic met(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1, 0, "cubic metres", 1) != 0)
        return -1;
    if (units_add(d, "cubic kilomet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e9, 0, "cubic kilometres",
                  1) != 0)
        return -1;
    if (units_add(d, "cubic decimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-3, 0,
                  "cubic decimetres", 0) != 0)
        return -1;
    if (units_add(d, "cubic centimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-6, 0,
                  "cubic centimetres", 1) != 0)
        return -1;
    if (units_add(d, "cubic millimet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-9, 0,
                  "cubic millimetres", 1) != 0)
        return -1;
    if (units_add(d, "cubic micromet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-18, 0,
                  "cubic micrometres", 1) != 0)
        return -1;
    if (units_add(d, "cubic nanomet(re|er)s?", DIM_VOLUME, CUBIC_METRE, 1e-27, 0,
                  "cubic nanometres", 1) != 0)
        return -1;
    if (units_add(d, "lit(re|er)s?", DIM_VOLUME, LITRE, 1, 0, "litres", 1) != 0) return -1;
    if (units_add(d, "millilit(re|er)s?", DIM_VOLUME, LITRE, 1e-3, 0, "millilitres", 1) != 0)
        return -1;
    if (units_add(d, "qt\\.", DIM_VOLUME, IMP_QUART, 1, 0, "qt.", 0) != 0) return -1;
    if (units_add(d, "gal", DIM_VOLUME, IMP_GALLON, 1, 0, "gal", 0) != 0) return -1;
    if (units_add(d, "pt", DIM_VOLUME, IMP_PINT, 1, 0, "pt", 0) != 0) return -1;
    if (units_add(d, "(?:fl.? oz.?|oz. fl.)", DIM_VOLUME, IMP_FL_OUNCE, 1, 0, "fl oz", 0) != 0)
        return -1;
    if (units_add(d, "quarts?", DIM_VOLUME, IMP_QUART, 1, 0, "quarts", 0) != 0) return -1;
    if (units_add(d, "gallons?", DIM_VOLUME, IMP_GALLON, 1, 0, "gallons", 0) != 0) return -1;
    if (units_add(d, "pints?", DIM_VOLUME, IMP_PINT, 1, 0, "pints", 0) != 0) return -1;
    if (units_add(d, "(fluid )?ounces?", DIM_VOLUME, IMP_FL_OUNCE, 1, 0, "fluid ounces", 0) != 0)
        return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Number formatting / parsing                                        */
/* ------------------------------------------------------------------ */

static void format_integer_grouped(const units_locale *loc, long long v, char *out, size_t cap) {
    char digits[64];
    int n = snprintf(digits, sizeof(digits), "%lld", v < 0 ? -v : v);
    size_t o = 0;
    if (v < 0 && o + 1 < cap) out[o++] = '-';
    for (int i = 0; i < n && o + 1 < cap; i++) {
        if (i > 0 && (n - i) % 3 == 0 && o + 1 < cap) out[o++] = loc->grouping;
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

static char *format_number(const units_locale *loc, double value) {
    int neg = value < 0;
    double av = fabs(value);
    long long scaled = (long long)floor(av * 100.0 + 0.5);
    if (neg) scaled = -scaled;
    long long ipart = scaled / 100;
    long long frac = scaled % 100;
    if (frac < 0) frac = -frac;
    char buf[128];
    format_integer_grouped(loc, ipart, buf, sizeof(buf));
    char *out;
    if (frac == 0) {
        out = strdup(buf);
    } else if (frac % 10 == 0) {
        size_t l = strlen(buf);
        out = (char *)malloc(l + 4);
        if (out) snprintf(out, l + 4, "%s%c%lld", buf, loc->decimal, frac / 10);
    } else {
        size_t l = strlen(buf);
        out = (char *)malloc(l + 5);
        if (out) snprintf(out, l + 5, "%s%c%02lld", buf, loc->decimal, frac);
    }
    return out;
}

/* DecimalFormat.parse: grouping separators are skipped and parsing stops at the
 * first character that cannot continue the number. */
static int parse_number_locale(const units_locale *loc, const char *s, size_t len, double *out) {
    char buf[160];
    if (len == 0 || len >= sizeof(buf)) return 0;
    size_t o = 0;
    int digits = 0, decimal = 0;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            digits++;
            buf[o++] = c;
        } else if (c == '-' && i == 0) {
            buf[o++] = c;
        } else if (c == loc->decimal && !decimal) {
            decimal = 1;
            buf[o++] = '.';
        } else if (c != loc->grouping || decimal) {
            break;
        }
    }
    if (digits == 0) return 0;
    buf[o] = '\0';
    *out = strtod(buf, NULL);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Conversion engine                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    unit_entry *unit;
    double value;
} conversion;

static double naturalness_score(double number) {
    double a = fabs(number);
    if (a < 1.0) return 1.0 / (a * a * 2.0);
    if (a < 100.0) return a - 50.0;
    return a * a;
}

static int get_metric_equivalents(units_data *d, double value, unit_entry *unit,
                                  conversion *out, size_t max_out) {
    for (size_t i = 0; i < d->n_metric_units; i++) {
        if (unit_equal(unit, d->metric_units[i])) return 0;
    }
    size_t n = 0;
    for (size_t i = 0; i < d->n_metric_units && n < max_out; i++) {
        unit_entry *m = d->metric_units[i];
        if (!unit_compatible(unit, m)) continue;
        out[n].unit = m;
        out[n].value = unit_convert_value(value, unit, m);
        n++;
    }
    /* stable insertion sort by naturalness */
    for (size_t i = 1; i < n; i++) {
        conversion key = out[i];
        double key_score = naturalness_score(key.value);
        size_t j = i;
        while (j > 0 && naturalness_score(out[j - 1].value) > key_score) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = key;
    }
    return (int)n;
}

static int vec_contains_str(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static void format_conversions(units_data *d, const conversion *convs, size_t n_convs,
                               ll_strvec *formatted) {
    for (size_t i = 0; i < n_convs; i++) {
        unit_entry *metric = convs[i].unit;
        double converted = convs[i].value;
        double rounded = floor(converted + 0.5);
        for (size_t si = 0; si < metric->n_symbols; si++) {
            if (formatted->n > 5) break;
            const char *symbol = metric->symbols[si];
            if (converted != 0 && fabs(converted - rounded) / fabs(converted) < 0.05 &&
                rounded != 0) {
                char *num = format_number(d->locale, rounded);
                if (num) {
                    size_t l = strlen(d->locale->approx) + strlen(num) + strlen(symbol) + 2;
                    char *fs = (char *)malloc(l);
                    if (fs) {
                        snprintf(fs, l, "%s%s %s", d->locale->approx, num, symbol);
                        if (!vec_contains_str(formatted, fs)) ll_strvec_push_owned(formatted, fs);
                        else free(fs);
                    }
                    free(num);
                }
            }
            char *fnum = format_number(d->locale, converted);
            if (fnum) {
                if (strcmp(fnum, "0") != 0) {
                    size_t l = strlen(fnum) + strlen(symbol) + 2;
                    char *fs = (char *)malloc(l);
                    if (fs) {
                        snprintf(fs, l, "%s %s", fnum, symbol);
                        if (!vec_contains_str(formatted, fs)) ll_strvec_push_owned(formatted, fs);
                        else free(fs);
                    }
                }
                free(fnum);
            }
        }
    }
}

typedef struct {
    size_t from, to;
    char *message;
    char *short_msg;
    ll_strvec suggestions;
} umatch;

typedef struct {
    umatch *items;
    size_t n, cap;
} umatch_vec;

static void umatch_free(umatch_vec *v) {
    for (size_t i = 0; i < v->n; i++) {
        free(v->items[i].message);
        free(v->items[i].short_msg);
        ll_strvec_free(&v->items[i].suggestions);
    }
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static umatch *umatch_push(umatch_vec *v, size_t from, size_t to, const char *msg,
                           const char *shortm) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        umatch *ni = (umatch *)realloc(v->items, nc * sizeof(*ni));
        if (!ni) return NULL;
        v->items = ni;
        v->cap = nc;
    }
    umatch *m = &v->items[v->n++];
    memset(m, 0, sizeof(*m));
    m->from = from;
    m->to = to;
    m->message = strdup(msg);
    m->short_msg = strdup(shortm);
    return m;
}

typedef struct {
    size_t start, end;
} range_t;

static int range_contains(const range_t *rs, size_t nr, size_t a, size_t b) {
    for (size_t i = 0; i < nr; i++)
        if (a >= rs[i].start && b <= rs[i].end) return 1;
    return 0;
}

static int pcre_find_next(ll_regex *re, const char *subj, size_t subj_len, size_t start,
                          pcre2_match_data *md, PCRE2_SIZE *ov) {
    int rc = pcre2_match(re->code, (PCRE2_SPTR)subj, subj_len, start, 0, md, NULL);
    if (rc < 0) return 0;
    PCRE2_SIZE *o = pcre2_get_ovector_pointer(md);
    for (int i = 0; i < 16; i++) ov[i] = i < rc * 2 ? o[i] : PCRE2_UNSET;
    return 1;
}

static int detect_number_range(const char *stext, size_t match_start, const char *value) {
    if (!value || value[0] != '-') return 0;
    if (match_start == 0) return 0;
    size_t p = match_start;
    size_t ndigits = 0;
    while (p > 0) {
        char c = stext[p - 1];
        if ((c >= '0' && c <= '9') || c == ',' || c == '.') {
            if (c >= '0' && c <= '9') ndigits++;
            p--;
        } else {
            break;
        }
    }
    if (ndigits == 0) return 0;
    if (p > 0) {
        char before = stext[p - 1];
        int word = (before >= 'a' && before <= 'z') || (before >= 'A' && before <= 'Z') ||
                   (before >= '0' && before <= '9') || before == '_';
        if (word) return 0;
    }
    return 1;
}

static int convert_and_check(units_data *d, const char *stext, size_t slen, size_t mstart,
                             size_t mend, const char *original, const char *value_str,
                             unit_entry *unit, double custom_value, int has_custom,
                             umatch_vec *matches, range_t *ignore, size_t *n_ignore,
                             size_t max_ignore) {
    if (*n_ignore < max_ignore) {
        ignore[*n_ignore].start = mstart;
        ignore[*n_ignore].end = mend;
        (*n_ignore)++;
    }
    /* search for existing conversion immediately after the match */
    int has_converted = 0;
    size_t conv_start = 0, conv_end = 0, conv_num_start = 0, conv_num_end = 0;
    size_t conv_unit_end = 0;
    if (d->converted_re) {
        pcre2_match_data *md = pcre2_match_data_create_from_pattern(d->converted_re->code, NULL);
        if (md) {
            const char *after = stext + mend;
            size_t after_len = slen - mend;
            if (pcre2_match(d->converted_re->code, (PCRE2_SPTR)after, after_len, 0, 0, md,
                            NULL) >= 0) {
                PCRE2_SIZE *o = pcre2_get_ovector_pointer(md);
                if (o[0] == 0) {
                    has_converted = 1;
                    conv_start = mend + o[0];
                    conv_end = mend + o[1];
                    conv_num_start = mend + o[2];
                    conv_num_end = mend + o[3];
                    conv_unit_end = mend + o[5];
                }
            }
            pcre2_match_data_free(md);
        }
    }
    double value = 0.0;
    if (has_custom) {
        value = custom_value;
    } else {
        char *vs = strndup(value_str, strlen(value_str));
        if (!vs) return -1;
        if (detect_number_range(stext, mstart, vs)) {
            memmove(vs, vs + 1, strlen(vs));
        }
        int ok = parse_number_locale(d->locale, vs, strlen(vs), &value);
        free(vs);
        if (!ok) return 0;
    }
    conversion convs[64];
    int n_conv = get_metric_equivalents(d, value, unit, convs, 64);
    ll_strvec formatted = {0};
    if (n_conv > 0) format_conversions(d, convs, (size_t)n_conv, &formatted);
    int converted_is_null = n_conv == 0;
    int rc = 0;
    if (converted_is_null && !has_converted) {
        /* already metric / no conversion needed */
    } else if (!has_converted) {
        umatch *m = umatch_push(matches, mstart, mend, d->locale->suggestion, d->locale->short_suggestion);
        if (!m) {
            ll_strvec_free(&formatted);
            return -1;
        }
        for (size_t i = 0; i < formatted.n; i++) {
            size_t l = strlen(original) + strlen(formatted.items[i]) + 4;
            char *s = (char *)malloc(l);
            if (s) {
                snprintf(s, l, "%s (%s)", original, formatted.items[i]);
                ll_strvec_push_owned(&m->suggestions, s);
            }
        }
    } else {
        /* check given conversion */
        if (*n_ignore < max_ignore) {
            ignore[*n_ignore].start = conv_start;
            ignore[*n_ignore].end = conv_end;
            (*n_ignore)++;
        }
        char *final_conv = strndup(stext + conv_start, conv_end - conv_start);
        if (!final_conv) {
            ll_strvec_free(&formatted);
            return -1;
        }
        /* trim */
        char *fc = final_conv;
        while (*fc && (unsigned char)*fc <= ' ') fc++;
        size_t fcl = strlen(fc);
        while (fcl > 0 && (unsigned char)fc[fcl - 1] <= ' ') fc[--fcl] = '\0';
        char *inner = NULL;
        if (fcl >= 2 && fc[0] == '(' && fc[fcl - 1] == ')')
            inner = strndup(fc + 1, fcl - 2);
        else
            inner = strdup(fc);
        if (inner && !converted_is_null) {
            int matched = 0;
            for (size_t i = 0; i < formatted.n; i++)
                if (strcmp(formatted.items[i], inner) == 0) { matched = 1; break; }
            if (matched) {
                free(inner);
                free(final_conv);
                ll_strvec_free(&formatted);
                return 0;
            }
        }
        /* find first unit pattern matching finalConvertedInText */
        unit_entry *converted_unit = NULL;
        size_t npat = d->n_patterns;
        for (size_t pi = 0; pi < npat; pi++) {
            pcre2_match_data *md = pcre2_match_data_create_from_pattern(d->patterns[pi].re->code, NULL);
            if (!md) continue;
            int found = pcre2_match(d->patterns[pi].re->code, (PCRE2_SPTR)fc, strlen(fc), 0, 0, md,
                                    NULL) >= 0;
            pcre2_match_data_free(md);
            if (found) {
                converted_unit = d->patterns[pi].unit;
                break;
            }
        }
        double converted_value = 0.0;
        int have_converted_value = 0;
        if (has_converted) {
            char *numstr = strndup(stext + conv_num_start, conv_num_end - conv_num_start);
            if (numstr) {
                have_converted_value = parse_number_locale(d->locale, numstr, strlen(numstr), &converted_value);
                free(numstr);
            }
        }
        if (converted_unit) {
            if (unit_equal(unit, converted_unit)) {
                free(inner);
                free(final_conv);
                ll_strvec_free(&formatted);
                return 0;
            }
            /* "(2 ft 6 inch)" check */
            if (has_converted) {
                char *ct = strndup(stext + conv_start, conv_end - conv_start);
                int is_feet_inch = 0;
                if (ct) {
                    /* trim and match \(\d+ (feet|ft) \d+ inch\) */
                    char *p = ct;
                    while (*p && (unsigned char)*p <= ' ') p++;
                    size_t pl = strlen(p);
                    while (pl > 0 && (unsigned char)p[pl - 1] <= ' ') p[--pl] = '\0';
                    if (p[0] == '(' && p[pl - 1] == ')') {
                        p[pl - 1] = '\0';
                        p++;
                        int d1 = 0, d2 = 0;
                        char *q = p;
                        while (*q >= '0' && *q <= '9') { q++; d1++; }
                        if (d1 > 0 && *q == ' ') {
                            q++;
                            if (strncmp(q, "feet", 4) == 0) q += 4;
                            else if (strncmp(q, "ft", 2) == 0) q += 2;
                            else d1 = 0;
                            if (d1 > 0 && *q == ' ') {
                                q++;
                                while (*q >= '0' && *q <= '9') { q++; d2++; }
                                if (d2 > 0 && strcmp(q, " inch") == 0) is_feet_inch = 1;
                            }
                        }
                    }
                    free(ct);
                }
                if (is_feet_inch) {
                    free(inner);
                    free(final_conv);
                    ll_strvec_free(&formatted);
                    return 0;
                }
            }
            if (!have_converted_value) {
                free(inner);
                free(final_conv);
                ll_strvec_free(&formatted);
                return 0;
            }
            if (converted_is_null) {
                if (!unit_compatible(unit, converted_unit)) {
                    umatch *m = umatch_push(matches, mstart, conv_end, d->locale->mismatch,
                                            d->locale->short_mismatch);
                    (void)m;
                } else {
                    double unit_converted = unit_convert_value(value, unit, converted_unit);
                    double diff = fabs(unit_converted - converted_value);
                    if (diff > 0.01) {
                        conversion one = {converted_unit, unit_converted};
                        ll_strvec rev = {0};
                        format_conversions(d, &one, 1, &rev);
                        int matches_trimmed = 0;
                        for (size_t i = 0; i < rev.n; i++)
                            if (strcmp(rev.items[i], inner) == 0) { matches_trimmed = 1; break; }
                        if (!matches_trimmed) {
                            umatch *m = umatch_push(matches, conv_num_start, conv_num_end,
                                                    d->locale->check, d->locale->short_check);
                            if (m) {
                                for (size_t i = 0; i < rev.n; i++)
                                    ll_strvec_push(&m->suggestions, rev.items[i]);
                            }
                        }
                        ll_strvec_free(&rev);
                    }
                }
            } else {
                /* converted to metric exists: check accuracy */
                if (n_conv > 0) {
                    unit_entry *metric_unit = convs[0].unit;
                    double computed = convs[0].value;
                    if (!(unit_equal(converted_unit, metric_unit) &&
                          fabs(converted_value - computed) < 0.01)) {
                        umatch *m = umatch_push(matches, mstart, conv_end, d->locale->check, d->locale->short_check);
                        if (m) {
                            for (size_t i = 0; i < formatted.n; i++) {
                                size_t l = strlen(original) + strlen(formatted.items[i]) + 4;
                                char *s = (char *)malloc(l);
                                if (s) {
                                    snprintf(s, l, "%s (%s)", original, formatted.items[i]);
                                    ll_strvec_push_owned(&m->suggestions, s);
                                }
                            }
                        }
                    }
                }
            }
        } else if (!converted_is_null) {
            umatch *m = umatch_push(matches, conv_num_start, conv_unit_end, d->locale->check_unknown,
                                    d->locale->short_check_unknown);
            if (m) {
                for (size_t i = 0; i < formatted.n; i++)
                    ll_strvec_push(&m->suggestions, formatted.items[i]);
            }
        }
        free(inner);
        free(final_conv);
    }
    ll_strvec_free(&formatted);
    return rc;
}

static int units_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t nt,
                       const char *text, ll_rule_match_vec *out) {
    units_data *d = (units_data *)ll_native_rule_data(lang, rule);
    if (!d || !tokens || nt < 1 || !text) return 0;
    size_t s_start = tokens[0].start;
    size_t s_end = tokens[0].sent_text_end >= s_start ? tokens[0].sent_text_end
                                                      : tokens[nt - 1].end;
    if (s_end > s_start + strlen(text)) s_end = strlen(text);
    char *stext = strndup(text + s_start, s_end - s_start);
    if (!stext) return -1;
    size_t slen = s_end - s_start;
    umatch_vec matches = {0};
    range_t ignore[256];
    size_t n_ignore = 0;
    int rc = 0;
    pcre2_match_data *md = pcre2_match_data_create(16, NULL);
    if (!md) {
        free(stext);
        return -1;
    }
    /* special patterns */
    ll_regex *sp[2] = {d->special_re1, d->special_re2};
    for (int sp_i = 0; sp_i < 2 && rc == 0; sp_i++) {
        if (!sp[sp_i]) continue;
        size_t pos = 0;
        while (pos <= slen) {
            PCRE2_SIZE ov[16];
            if (!pcre_find_next(sp[sp_i], stext, slen, pos, md, ov)) break;
            size_t mstart = ov[0], mend = ov[1];
            size_t g1s = ov[2], g1e = ov[3], g2s = ov[4], g2e = ov[5];
            char *f1 = strndup(stext + g1s, g1e - g1s);
            char *f2 = strndup(stext + g2s, g2e - g2s);
            double feet = 0, inch = 0;
            int ok1 = f1 && parse_number_locale(d->locale, f1, strlen(f1), &feet);
            int ok2 = f2 && parse_number_locale(d->locale, f2, strlen(f2), &inch);
            free(f1);
            free(f2);
            if (ok1 && !range_contains(ignore, n_ignore, mstart, mend)) {
                double val = feet + (ok2 ? inch / 12.0 : 0.0);
                char *orig = strndup(stext + mstart, mend - mstart);
                if (orig) {
                    /* unit is FEET: find unit entry for FEET */
                    unit_entry *feet_unit = NULL;
                    for (size_t ui = 0; ui < d->n_units; ui++) {
                        unit_entry *u = d->units[ui];
                        if (u->dim == DIM_LENGTH && fabs(u->factor - FEET) < 1e-12) {
                            feet_unit = u;
                            break;
                        }
                    }
                    if (feet_unit)
                        convert_and_check(d, stext, slen, mstart, mend, orig, NULL, feet_unit, val,
                                          1, &matches, ignore, &n_ignore, 256);
                    free(orig);
                }
            }
            pos = mend > pos ? mend : pos + 1;
        }
    }
    /* unit patterns: metric first, then non-metric */
    for (int pass = 0; pass < 2 && rc == 0; pass++) {
        int want_metric = pass == 0;
        for (size_t pi = 0; pi < d->n_patterns && rc == 0; pi++) {
            unit_pattern *up = &d->patterns[pi];
            int is_metric = unit_in_metric_list(d, up->unit);
            if (is_metric != want_metric) continue;
            size_t pos = 0;
            while (pos <= slen) {
                PCRE2_SIZE ov[16];
                if (!pcre_find_next(up->re, stext, slen, pos, md, ov)) break;
                size_t mstart = ov[0], mend = ov[1];
                size_t g1s = ov[2], g1e = ov[3];
                if (mend <= mstart) {
                    pos = mstart + 1;
                    continue;
                }
                if (!range_contains(ignore, n_ignore, mstart, mend)) {
                    char *orig = strndup(stext + mstart, mend - mstart);
                    char *val = strndup(stext + g1s, g1e - g1s);
                    if (orig && val)
                        convert_and_check(d, stext, slen, mstart, mend, orig, val, up->unit, 0, 0,
                                          &matches, ignore, &n_ignore, 256);
                    free(orig);
                    free(val);
                }
                pos = mend > pos ? mend : pos + 1;
            }
        }
    }
    pcre2_match_data_free(md);
    /* remove anti-pattern matches */
    for (size_t ai = 0; ai < d->n_anti; ai++) {
        size_t pos = 0;
        while (pos <= slen) {
            pcre2_match_data *amd = pcre2_match_data_create(16, NULL);
            if (!amd) break;
            int found = pcre2_match(d->anti_res[ai]->code, (PCRE2_SPTR)stext, slen, pos, 0, amd,
                                    NULL) >= 0;
            PCRE2_SIZE *o = pcre2_get_ovector_pointer(amd);
            size_t as = found ? o[0] : 0, ae = found ? o[1] : 0;
            pcre2_match_data_free(amd);
            if (!found) break;
            size_t w = 0;
            for (size_t i = 0; i < matches.n; i++) {
                umatch *m = &matches.items[i];
                int remove = (as <= m->from && ae >= m->from) || (as <= m->to && ae >= m->to);
                if (remove) {
                    free(m->message);
                    free(m->short_msg);
                    ll_strvec_free(&m->suggestions);
                } else {
                    if (w != i) matches.items[w] = matches.items[i];
                    w++;
                }
            }
            matches.n = w;
            pos = ae > pos ? ae + 1 : pos + 1;
        }
    }
    /* deduplicate matches with equal start: longer wins */
    for (size_t i = 0; i < matches.n; i++) {
        for (size_t j = i + 1; j < matches.n;) {
            if (matches.items[j].from == matches.items[i].from) {
                if (matches.items[j].to > matches.items[i].to) {
                    free(matches.items[i].message);
                    free(matches.items[i].short_msg);
                    ll_strvec_free(&matches.items[i].suggestions);
                    matches.items[i] = matches.items[j];
                } else {
                    free(matches.items[j].message);
                    free(matches.items[j].short_msg);
                    ll_strvec_free(&matches.items[j].suggestions);
                }
                for (size_t k = j + 1; k < matches.n; k++) matches.items[k - 1] = matches.items[k];
                matches.n--;
            } else {
                j++;
            }
        }
    }
    for (size_t i = 0; i < matches.n && rc == 0; i++) {
        umatch *m = &matches.items[i];
        const char **sptr = NULL;
        if (m->suggestions.n > 0) {
            sptr = (const char **)malloc(m->suggestions.n * sizeof(char *));
            if (sptr)
                for (size_t k = 0; k < m->suggestions.n; k++) sptr[k] = m->suggestions.items[k];
        }
        if (ll_native_push_match(out, rule, s_start + m->from, s_start + m->to, m->message,
                                 m->short_msg, sptr, sptr ? m->suggestions.n : 0) != 0)
            rc = -1;
        free(sptr);
    }
    umatch_free(&matches);
    free(stext);
    return rc;
}

static int units_add_regex(units_data *d, const char *pattern, ll_regex **out) {
    char err[64];
    return ll_regex_compile(&d->pool, pattern, 0, 0, out, err, sizeof(err));
}

typedef struct {
    const char *pattern;
    unit_dim dim;
    double base, factor;
    const char *symbol;
    int metric;
    int temp_kind;
} unit_def;

static int units_add_all(units_data *d, const unit_def *units, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (units_add(d, units[i].pattern, units[i].dim, units[i].base, units[i].factor,
                      units[i].temp_kind, units[i].symbol, units[i].metric) != 0)
            return -1;
    return 0;
}

/* Order and symbols as in the German UnitConversionRule. */
static int units_add_german(units_data *d) {
    static const unit_def units[] = {
        {"Kilo(gramm)?", DIM_MASS, KILOGRAM, 1, "Kilogramm", 1, 0},
        {"Gramm", DIM_MASS, KILOGRAM, 1e-3, "Gramm", 1, 0},
        {"Tonnen?", DIM_MASS, KILOGRAM, 1e3, "Tonnen", 1, 0},
        {"Pfund", DIM_MASS, POUND, 1, "Pfund", 0, 0},
        {"Meilen?", DIM_LENGTH, MILE, 1, "Meile", 0, 0},
        {"Yard", DIM_LENGTH, YARD, 1, "Yard", 0, 0},
        {"Fuß", DIM_LENGTH, FEET, 1, "Fuß", 0, 0},
        {"Zoll", DIM_LENGTH, INCH, 1, "Zoll", 0, 0},
        {"(Kilometer pro Stunde|Stundenkilometer)", DIM_SPEED, KILOMETRE_PER_HOUR, 1,
         "Kilometer pro Stunde", 1, 0},
        {"Meilen pro Stunde", DIM_SPEED, MILE_PER_HOUR, 1, "Meilen pro Stunde", 0, 0},
        {"Meter", DIM_LENGTH, 1.0, 1, "Meter", 1, 0},
        {"Kilometer", DIM_LENGTH, 1.0, 1e3, "Kilometer", 1, 0},
        {"Zentimeter", DIM_LENGTH, 1.0, 1e-2, "Zentimeter", 1, 0},
        {"Millimeter", DIM_LENGTH, 1.0, 1e-3, "Millimeter", 1, 0},
        {"Mikrometer", DIM_LENGTH, 1.0, 1e-6, "Mikrometer", 1, 0},
        {"Nanometer", DIM_LENGTH, 1.0, 1e-9, "Nanometer", 1, 0},
        {"Pikometer", DIM_LENGTH, 1.0, 1e-12, "Pikometer", 1, 0},
        {"Femtometer", DIM_LENGTH, 1.0, 1e-15, "Femtometer", 1, 0},
        {"Quadratmeter", DIM_AREA, SQUARE_METRE, 1, "Quadratmeter", 1, 0},
        {"Hektar", DIM_AREA, SQUARE_METRE, 1e4, "Hektar", 1, 0},
        {"Ar", DIM_AREA, SQUARE_METRE, 1e2, "Ar", 1, 0},
        {"Quadratkilometer", DIM_AREA, SQUARE_METRE, 1e6, "Quadratkilometer", 1, 0},
        {"Quadratzentimeter", DIM_AREA, SQUARE_METRE, 1e-4, "Quadratzentimeter", 1, 0},
        {"Quadratmillimeter", DIM_AREA, SQUARE_METRE, 1e-6, "Quadratmillimeter", 1, 0},
        {"Quadratmikrometer", DIM_AREA, SQUARE_METRE, 1e-12, "Quadratmikrometer", 1, 0},
        {"Quadratnanometer", DIM_AREA, SQUARE_METRE, 1e-18, "Quadratnanometer", 1, 0},
        {"Kubikmeter", DIM_VOLUME, CUBIC_METRE, 1, "Kubikmeter", 1, 0},
        {"Kubikkilometer", DIM_VOLUME, CUBIC_METRE, 1e9, "Kubikkilometer", 1, 0},
        {"Kubikzentimeter", DIM_VOLUME, CUBIC_METRE, 1e-6, "Kubikzentimeter", 1, 0},
        {"Kubikmillimeter", DIM_VOLUME, CUBIC_METRE, 1e-9, "Kubikmillimeter", 1, 0},
        {"Kubikmikrometer", DIM_VOLUME, CUBIC_METRE, 1e-18, "Kubikmikrometer", 1, 0},
        {"Kubiknanometer", DIM_VOLUME, CUBIC_METRE, 1e-27, "Kubiknanometer", 1, 0},
        {"Liter", DIM_VOLUME, LITRE, 1, "Liter", 1, 0},
        {"Milliliter", DIM_VOLUME, LITRE, 1e-3, "Milliliter", 1, 0},
        {"(?:Grad)? Fahrenheit", DIM_TEMP, 0, 1, "Grad Fahrenheit", 0, 1},
        {"(?:Grad)? Celsius", DIM_TEMP, 0, 1, "Grad Celsius", 1, 0},
    };
    return units_add_all(d, units, sizeof(units) / sizeof(units[0]));
}

/* Portuguese units; order and symbols as in PortugueseUnitConversionRule. */
static int units_add_portuguese(units_data *d) {
    static const unit_def units[] = {
        {"(qui|ki)lo(grama)?", DIM_MASS, KILOGRAM, 1, "quilogramas", 1, 0},
        {"grama", DIM_MASS, KILOGRAM, 1e-3, "gramas", 1, 0},
        {"toneladas?", DIM_MASS, KILOGRAM, 1e3, "toneladas", 1, 0},
        {"libras?", DIM_MASS, POUND, 1, "libras", 0, 0},
        {"onças?", DIM_MASS, OUNCE, 1, "onças", 0, 0},
        {"milhas?", DIM_LENGTH, MILE, 1, "milhas", 0, 0},
        {"jardas?", DIM_LENGTH, YARD, 1, "jardas", 0, 0},
        {"pés?", DIM_LENGTH, FEET, 1, "pés", 0, 0},
        {"polegadas?", DIM_LENGTH, INCH, 1, "polegadas", 0, 0},
        {"(qu|k)ilômetros? por hora", DIM_SPEED, KILOMETRE_PER_HOUR, 1, "quilômetros por hora", 1, 0},
        {"milhas? por hora", DIM_SPEED, MILE_PER_HOUR, 1, "milhas por hora", 0, 0},
        {"metros?", DIM_LENGTH, 1.0, 1, "metros", 1, 0},
        {"(qu|k)ilômetros?", DIM_LENGTH, 1.0, 1e3, "quilômetros", 1, 0},
        {"decímetros?", DIM_LENGTH, 1.0, 1e-1, "decímetros", 0, 0},
        {"centímetros?", DIM_LENGTH, 1.0, 1e-2, "centímetros", 1, 0},
        {"milímetros?", DIM_LENGTH, 1.0, 1e-3, "milímetros", 1, 0},
        {"micrômetros?", DIM_LENGTH, 1.0, 1e-6, "micrômetros", 1, 0},
        {"nanômetros?", DIM_LENGTH, 1.0, 1e-9, "nanômetros", 1, 0},
        {"picômetros?", DIM_LENGTH, 1.0, 1e-12, "picômetros", 1, 0},
        {"fentômetros?", DIM_LENGTH, 1.0, 1e-15, "fentômetros", 1, 0},
        {"metros? quadrados?", DIM_AREA, SQUARE_METRE, 1, "metros quadrados", 1, 0},
        {"hectar(es)?", DIM_AREA, SQUARE_METRE, 1e4, "hectares", 1, 0},
        {"ares?", DIM_AREA, SQUARE_METRE, 1e2, "ares", 1, 0},
        {"(k|qui)ilômetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e6, "quilômetros quadrados", 1, 0},
        {"decímetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e-2, "decímetros quadrados", 0, 0},
        {"centímetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e-4, "centímetros quadrados", 1, 0},
        {"milímetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e-6, "milímetros quadrados", 1, 0},
        {"micrômetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e-12, "micrômetros quadrados", 1, 0},
        {"nanômetros? quadrados?", DIM_AREA, SQUARE_METRE, 1e-18, "nanômetros quadrados", 1, 0},
        {"metros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1, "metros cúbicos", 1, 0},
        {"(k|qu)ilômetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e9, "quilômetros cúbicos", 1, 0},
        {"decímetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e-3, "decímetros cúbicos", 0, 0},
        {"centímetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e-6, "centímetros cúbicos", 1, 0},
        {"milímetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e-9, "milímetros cúbicos", 1, 0},
        {"micrômetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e-18, "micrômetros cúbicos", 1, 0},
        {"nanômetros? cúbicos?", DIM_VOLUME, CUBIC_METRE, 1e-27, "nanômetros cúbicos", 1, 0},
        {"litros?", DIM_VOLUME, LITRE, 1, "litros", 1, 0},
        {"mililitros?", DIM_VOLUME, LITRE, 1e-3, "mililitros", 1, 0},
        {"(?:Graus)? Fahrenheit", DIM_TEMP, 0, 1, "graus Fahrenheit", 0, 1},
        {"(?:Graus)? (Celsi[ou]s|[cC]entígrados?)", DIM_TEMP, 0, 1, "graus Celsius", 1, 0},
    };
    return units_add_all(d, units, sizeof(units) / sizeof(units[0]));
}

typedef enum { UNITS_US, UNITS_IMPERIAL, UNITS_PT, UNITS_DE } units_kind;

static int add_units_rule(ll_language *lang, const char *id, units_kind kind, const char *name,
                          const char *cat_name, const char *url, int picky, char *err,
                          size_t errsz) {
    units_data *d = (units_data *)calloc(1, sizeof(*d));
    if (!d) return -1;
    d->locale = kind == UNITS_PT ? &LOCALE_PT : kind == UNITS_DE ? &LOCALE_DE : &LOCALE_EN;
    int rc = units_add_base(d);
    if (rc == 0 && kind == UNITS_PT) rc = units_add_portuguese(d);
    if (rc == 0 && kind == UNITS_DE) rc = units_add_german(d);
    if (rc == 0 && (kind == UNITS_US || kind == UNITS_IMPERIAL)) rc = units_add_general(d);
    if (rc == 0 && kind == UNITS_US) rc = units_add_us(d);
    if (rc == 0 && kind == UNITS_IMPERIAL) rc = units_add_imperial(d);
    if (rc != 0) {
        units_data_free(d);
        ll_set_error(err, errsz, "cannot initialize unit conversion patterns");
        return -1;
    }
    if (units_add_regex(d,
                        "\\s*\\((?:ca. )?(-?[0-9]{1,32}[0-9,.]{0,32})\\s*([^)]+)\\s*\\)",
                        &d->converted_re) != 0)
        rc = -1;
    if (rc == 0 &&
        units_add_regex(d,
                        "(?:(?<=[^\xC2\xBA\xC2\xB0\\d]))\\s(\\d+)(?:ft|\xE2\x80\xB2|')\\s*(\\d+)\\s*(?:in|\"|\xE2\x80\xB3)?",
                        &d->special_re1) != 0)
        rc = -1;
    if (rc == 0 &&
        units_add_regex(d,
                        "(?:(?<=[^\xC2\xBA\xC2\xB0\\d\\s]))(\\d+)(?:ft|\xE2\x80\xB2|')\\s*(\\d+)\\s*(?:in|\"|\xE2\x80\xB3)?",
                        &d->special_re2) != 0)
        rc = -1;
    static const char *const anti[] = {
        "\\s?\\d+'\\d\\d\\d\\s?", "\\d+[-\xE2\x80\x90\xE2\x80\x93]\\d+", "\\d+/\\d+",
        "\\d+:\\d+", "Pfund Sterling", "\\d+\xE2\x81\x84\\d+"};
    if (rc == 0) {
        for (size_t i = 0; i < 6; i++) {
            if (units_add_regex(d, anti[i], &d->anti_res[i]) != 0) {
                rc = -1;
                break;
            }
            d->n_anti++;
        }
    }
    if (rc != 0) {
        units_data_free(d);
        ll_set_error(err, errsz, "cannot compile unit conversion patterns");
        return -1;
    }
    return ll_native_add_rule(lang, id, name, "STYLE", cat_name, "style", url, 0, picky,
                              units_match, NULL, d, units_data_free, err, errsz);
}

int ll_units_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                               char *err, size_t errsz) {
    (void)data_dir;
    if (!lang || !lang_code) return 0;
    static const char *const en_name =
        "Suggests or checks conversion of units to their metric equivalents.";
    static const char *const en_url =
        "https://languagetool.org/insights/post/imperial-metric-system/";
    if (ll_is_german_code(lang_code))
        return add_units_rule(lang, "EINHEITEN_METRISCH", UNITS_DE,
                              "Schlägt vor oder überprüft Angaben des metrischen Äquivalentes bei "
                              "bestimmten Maßeinheiten.",
                              "Stil", NULL, 0, err, errsz);
    if (ll_is_portuguese_code(lang_code))
        return add_units_rule(lang, "UNIDADES_METRICAS", UNITS_PT,
                              "Sugere ou verifica informações equivalentes à métrica de unidades "
                              "de medida específicas.",
                              ll_portuguese_category(lang_code, "STYLE"), NULL, 0, err, errsz);
    if (strcmp(lang_code, "en") == 0 || strcmp(lang_code, "en-US") == 0)
        return add_units_rule(lang, "METRIC_UNITS_EN_US", UNITS_US, en_name, "Style", en_url, 1,
                              err, errsz);
    if (strcmp(lang_code, "en-GB") == 0 || strcmp(lang_code, "en-AU") == 0 ||
        strcmp(lang_code, "en-CA") == 0 || strcmp(lang_code, "en-NZ") == 0)
        return add_units_rule(lang, "METRIC_UNITS_EN_IMPERIAL", UNITS_IMPERIAL, en_name, "Style",
                              en_url, 1, err, errsz);
    return 0;
}
