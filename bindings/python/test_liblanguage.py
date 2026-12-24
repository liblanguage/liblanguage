"""Unit tests for the liblanguage Python bindings (unittest)."""

import os
import tempfile
import unittest

from liblanguage import (
    FEATURE_GRAMMAR,
    FEATURE_SPELLING,
    CheckOptions,
    Engine,
    LanguageError,
    SPAN_HIDDEN,
    Span,
    __version__,
    supported_languages,
    version,
)


class TestLibLanguage(unittest.TestCase):
    def test_version(self):
        self.assertEqual(version(), __version__)

    def test_spanish_basic(self):
        with Engine() as engine:
            engine.load_language("es")
            matches = engine.check("LA semana pasada no vino.", "es")
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "MAYUSCULAS_INICIO_FRASE")
            self.assertEqual(m.text, "LA")
            self.assertEqual((m.start, m.end), (0, 2))
            self.assertEqual((m.line, m.column), (1, 1))
            self.assertEqual(m.suggestions, ("La",))

    def test_rule_filter_and_utf8_offsets(self):
        with Engine() as engine:
            engine.load_language("es")
            opts = CheckOptions(rules=["DIACRITICS_01"])
            matches = engine.check("El niño Capitulo 3.", "es", opts)
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "DIACRITICS_01[2]")
            self.assertEqual(m.text, "Capitulo")
            # "El niño " is 8 code points but 9 UTF-8 bytes.
            self.assertEqual((m.start, m.end), (9, 17))
            self.assertEqual((m.line, m.column), (1, 9))
            self.assertEqual(m.suggestions, ("Capítulo",))

    def test_galician(self):
        with Engine() as engine:
            engine.load_language("gl")
            matches = engine.check("Os can está no prado.", "gl")
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "GENERAL_NUMBER_AGREEMENT_ERRORS[1]")
            self.assertEqual(m.text, "Os can")
            self.assertEqual(m.suggestions, ("O can", "Os cans"))

            opts = CheckOptions(rules=["CLITICS_01[1]"])
            matches = engine.check("Volo dixen", "gl", opts)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Díxenvolo",))

    def test_italian(self):
        with Engine() as engine:
            engine.load_language("it")
            matches = engine.check("Lunedì 7 ottobre 2014", "it")
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "DATE_WEEKDAY[1]")
            self.assertEqual(m.text, "Lunedì 7 ottobre 2014")
            self.assertIn("martedì", m.message)
            self.assertEqual(engine.check("Martedì 7 ottobre 2014", "it"), [])

    def test_danish(self):
        with Engine() as engine:
            engine.load_language("da")
            matches = engine.check("Nu har hunden hunden aldrig gået så meget.", "da")
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "Ordgentagelse[1]")
            self.assertEqual(m.text, "hunden hunden")
            self.assertEqual(m.suggestions, ("hunden",))
            self.assertEqual(engine.check("Nu har hunden aldrig gået så meget.", "da"), [])

    def test_asturian(self):
        with Engine() as engine:
            engine.load_language("ast")
            matches = engine.check("Falo con los correutores.", "ast",
                                   CheckOptions(rules=["CON_CONTR"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("colos",))
            self.assertIsNotNone(engine.rule("ast", "MORFOLOGIK_RULE_AST"))

    def test_breton(self):
        with Engine() as engine:
            engine.load_language("br")
            matches = engine.check("France a zo ur vro.", "br", CheckOptions(rules=["BR_TOPO"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Frañs", "bro-C’hall"))
            matches = engine.check("Evel-juste", "br",
                                   CheckOptions(rules=["MORFOLOGIK_RULE_BR_FR"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].text, "juste")

    def test_catalan_variants(self):
        text = "Vull coneixer més coses."
        with Engine() as engine:
            engine.load_language("ca").load_language("ca-ES-valencia")
            for lang, want in (("ca", "conèixer"), ("ca-ES-valencia", "conéixer")):
                matches = engine.check(text, lang)
                self.assertEqual(len(matches), 1)
                self.assertEqual(matches[0].suggestions[0], want)

    def test_german_variants(self):
        with Engine() as engine:
            engine.load_language("de-DE").load_language("de-CH")
            for lang, text, want in (("de-DE", "Das Straßen ist nass.", "Die Straßen"),
                                     ("de-CH", "Das Strassen ist nass.", "Die Strasse")):
                matches = engine.check(text, lang, CheckOptions(rules=["DE_AGREEMENT"]))
                self.assertEqual(len(matches), 1)
                self.assertIn(want, matches[0].suggestions)

    def test_portuguese_variants(self):
        with Engine() as engine:
            engine.load_language("pt-BR").load_language("pt-PT")
            for lang, want in (("pt-BR", "bebê"), ("pt-PT", "bebé")):
                matches = engine.check("Carrinho de bebe.", lang, CheckOptions(rules=["DIACRITICS"]))
                self.assertEqual([m.suggestions[0] for m in matches], [want])
            self.assertTrue(engine.speller("pt-BR").check("deteção"))
            self.assertFalse(engine.speller("pt-PT").check("deteção"))

    def test_slovak(self):
        with Engine() as engine:
            engine.load_language("sk")
            matches = engine.check('Toto je ("test").', "sk")
            self.assertTrue(any(m.rule_id == "POCITACOVE_UVODZOVKY[1]" and m.suggestions == ("„",)
                                for m in matches))

    def test_english(self):
        with Engine() as engine:
            engine.load_language("en")
            matches = engine.check("He don't like fish.", "en")
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "HE_VERB_AGR[1]")
            self.assertEqual(m.text, "do")
            self.assertEqual((m.start, m.end), (3, 5))
            self.assertEqual(m.suggestions, ("does", "did"))

            # Typographic apostrophe is normalized for analysis.
            matches = engine.check("He don’t like fish.", "en")
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "HE_VERB_AGR[1]")

            opts = CheckOptions(rules=["LOOK_SLIKE"], include_disabled=True)
            matches = engine.check("This sound slike an error.", "en", opts)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("sounds like",))

            opts = CheckOptions(rules=["ARTICLE_MISSING[14]"], include_disabled=True)
            matches = engine.check("He was waiting by river.", "en", opts)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("a river", "the river"))

    def test_spanish_spelling(self):
        with Engine() as engine:
            engine.load_language("es")
            opts = CheckOptions(rules=["MORFOLOGIK_RULE_ES"])
            matches = engine.check("hicistes", "es", opts)
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "MORFOLOGIK_RULE_ES")
            self.assertEqual(m.category_id, "TYPOS")
            self.assertEqual(m.text, "hicistes")
            self.assertEqual(m.suggestions, ("hiciste", "hicisteis"))

            matches = engine.check("esque", "es", opts)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "es que")

            self.assertEqual(engine.check("Del libro de los cinco anillos", "es", opts), [])

    def test_english_spelling(self):
        with Engine() as engine:
            engine.load_language("en")
            opts = CheckOptions(rules=["MORFOLOGIK_RULE_EN_US"])
            matches = engine.check("This sentenc contains a spelling mistake.", "en", opts)
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.rule_id, "MORFOLOGIK_RULE_EN_US")
            self.assertEqual(m.text, "sentenc")
            self.assertEqual(m.suggestions[0], "sentence")

            matches = engine.check("alot", "en", opts)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "a lot")

            self.assertEqual(engine.check("You couldn't; he didn't; it doesn't.", "en", opts), [])

            matches = engine.check("colour", "en", opts)
            self.assertEqual(len(matches), 1)
            self.assertIn("is British English", matches[0].message)
            self.assertEqual(matches[0].suggestions, ("color",))

    def test_multiline_offsets_and_empty_result(self):
        with Engine() as engine:
            engine.load_language("es")
            matches = engine.check("Todo correcto.\nOtra línea correcta.", "es")
            self.assertEqual(matches, [])
            opts = CheckOptions(rules=["MAYUSCULAS_INICIO_FRASE"])
            matches = engine.check("Todo correcto.\nLA segunda línea.", "es", opts)
            self.assertEqual(len(matches), 1)
            m = matches[0]
            self.assertEqual(m.text, "LA")
            self.assertEqual(m.line, 2)
            self.assertEqual(m.column, 1)


    def test_concurrent_checks(self):
        from concurrent.futures import ThreadPoolExecutor

        with Engine() as engine:
            engine.load_language("es")
            engine.load_language("gl")
            jobs = [
                ("LA semana pasada no vino.", "es", "MAYUSCULAS_INICIO_FRASE"),
                ("Os can está no prado.", "gl", "GENERAL_NUMBER_AGREEMENT_ERRORS[1]"),
            ] * 4

            def run(job):
                text, lang, rule = job
                matches = engine.check(text, lang)
                return any(m.rule_id.startswith(rule) for m in matches)

            with ThreadPoolExecutor(max_workers=4) as pool:
                results = list(pool.map(run, jobs))
            self.assertTrue(all(results))

    def test_missing_and_damaged_data(self):
        with tempfile.TemporaryDirectory() as root, Engine(data_root=root) as engine:
            os.mkdir(os.path.join(root, "it"))  # empty directory
            for code in ("pt-BR", "it"):
                self.assertFalse(engine.is_installed(code))
                with self.assertRaises(LanguageError) as cm:
                    engine.load_language(code)
                self.assertEqual(cm.exception.status, -11)  # LL_ERROR_NOT_FOUND
                self.assertIn(os.path.join(root, code[:2]), str(cm.exception))
            for content in (b"LLBD", b"<html>", b""):
                with open(os.path.join(root, "it", "language.llpack"), "wb") as handle:
                    handle.write(content)
                self.assertTrue(engine.is_installed("it"))
                with self.assertRaises(LanguageError) as cm:
                    engine.load_language("it")
                self.assertEqual(cm.exception.status, -5)  # LL_ERROR_LOAD_FAILED
                self.assertIn("language.llpack", str(cm.exception))

    def test_data_paths(self):
        data = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "data"))
        with tempfile.TemporaryDirectory() as root, tempfile.TemporaryDirectory() as other:
            with Engine(data_root=root) as engine:
                # Only data_root counts, not the compiled-in directories.
                self.assertFalse([x.code for x in engine.available() if x.features & FEATURE_GRAMMAR])
                os.symlink(os.path.join(data, "gl"), os.path.join(root, "gl"))
                os.symlink(os.path.join(data, "sk"), os.path.join(other, "sk"))
                self.assertIsNone(engine.find_available("sk"))
                engine.add_data_path(other)
                found = [x.code for x in engine.available() if x.features & FEATURE_GRAMMAR]
                self.assertTrue({"gl", "sk"} <= {code.split("-")[0] for code in found})
                self.assertNotIn("es", found)
                engine.load_language("sk")
                self.assertEqual(engine.find_available("sk").data_dir, os.path.join(other, "sk"))
                self.assertIsNone(engine.find_available("es"))

    def test_is_spelling(self):
        with Engine() as engine:
            engine.load_language("es")
            matches = engine.check("Los niños juega con la pelotta.", "es")
            self.assertEqual([m.text for m in matches if m.is_spelling], ["pelotta"])
            self.assertTrue([m for m in matches if not m.is_spelling])

    def test_errors(self):
        with Engine() as engine:
            with self.assertRaises(LanguageError) as cm:
                engine.load_language("xx")
            self.assertEqual(cm.exception.status, -3)  # LL_ERROR_UNSUPPORTED_LANGUAGE
            self.assertFalse(engine.is_installed("xx"))
            with self.assertRaises(LanguageError) as cm:
                engine.check("Hola.", "es")
            self.assertEqual(cm.exception.status, -4)  # LL_ERROR_LANGUAGE_NOT_LOADED
            engine.load_language("es")
            with self.assertRaises(ValueError):
                engine.check("Hola\x00mundo", "es")
        with self.assertRaises(LanguageError) as cm:
            Engine().check("Hola.", "es")
        self.assertEqual(cm.exception.status, -4)

    def test_data_root_and_context_manager(self):
        import os

        root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "data"))
        engine = Engine(data_root=root)
        engine.load_language("gl")
        self.assertEqual(len(engine.check("Os can está no prado.", "gl")), 1)
        engine.close()
        engine.close()
        with self.assertRaises(LanguageError):
            engine.check("Os can está no prado.", "gl")



    def test_introspection(self):
        langs = supported_languages()
        self.assertEqual(
            [x.code for x in langs],
            ["es", "gl", "it", "da", "sk", "en",
             "en-US", "en-GB", "en-AU", "en-CA", "en-NZ", "en-ZA", "ro", "fr",
             "pt", "pt-PT", "pt-BR", "pt-AO", "pt-MZ",
             "de", "de-DE", "de-AT", "de-CH",
             "ca", "ca-ES-valencia", "ca-ES-balear", "ast", "br"],
        )
        en = next(x for x in langs if x.code == "en")
        self.assertEqual(en.locale, "en-US")
        self.assertTrue(en.features & FEATURE_SPELLING)
        with Engine() as engine:
            engine.load_language("es")
            loaded = engine.languages()
            self.assertEqual(len(loaded), 1)
            self.assertEqual(loaded[0].code, "es")
            self.assertEqual(loaded[0].rule_count, 1753)
            self.assertGreater(loaded[0].category_count, 0)
            rules = engine.rules("es")
            self.assertEqual(len(rules), 1753)
            spelling = engine.rule("es", "MORFOLOGIK_RULE_ES")
            self.assertIsNotNone(spelling)
            self.assertTrue(spelling.is_spelling)
            self.assertEqual(spelling.category_id, "TYPOS")
            diac = engine.rule("es", "DIACRITICS_01")
            self.assertIsNotNone(diac)
            self.assertTrue(diac.has_filter)
            self.assertEqual(diac.full_id, "DIACRITICS_01[2]")
            self.assertIsNone(engine.rule("es", "NO_SUCH_RULE"))
            cats = engine.categories("es")
            self.assertTrue(any(c.id == "TYPOS" and c.rule_count >= 1 for c in cats))

    def test_rule_options_and_metadata(self):
        with Engine() as engine:
            engine.load_language("es")
            engine.load_language("gl")
            matches = engine.check("Capitulo 3.", "es")
            self.assertTrue(matches)
            self.assertEqual(matches[0].category_name, "Diacríticos (tilde)")

            extension = engine.rule("es", "PUNTUACION_REPETIDA")
            self.assertIsNotNone(extension)
            self.assertTrue(extension.is_regexp)
            self.assertEqual(extension.category_id, "PUNCTUATION")
            matches = engine.check("¿Cómo estás??", "es")
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "PUNTUACION_REPETIDA")
            self.assertEqual(matches[0].message, "Un solo signo es suficiente.")
            self.assertEqual(matches[0].suggestions, ("?",))
            self.assertEqual(engine.check("¿Qué tal?!", "es", CheckOptions(rules=["PUNTUACION_REPETIDA"])), [])
            matches = engine.check("¡Hola!!!", "es", CheckOptions(rules=["PUNTUACION_REPETIDA"]))
            self.assertEqual([m.suggestions for m in matches], [("!",)])
            matches = engine.check("Tú lo sabe.", "es",
                                   CheckOptions(rules=["TU_CONCORDANCIA[1]"]))
            self.assertEqual([(m.rule_id, m.suggestions) for m in matches],
                             [("TU_CONCORDANCIA[1]", ("sabes",))])
            matches = engine.check("El jugo de sabia es útil.", "es",
                                   CheckOptions(rules=["SABIA_SAVIA"]))
            self.assertEqual([(m.rule_id, m.suggestions) for m in matches],
                             [("SABIA_SAVIA", ("savia",))])
            self.assertEqual(engine.check("Me acuerdo de que vino.", "es",
                                          CheckOptions(rules=["ACORDARSE_DE[1]"])), [])

            matches = engine.check("hicistes", "es")
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "MORFOLOGIK_RULE_ES")
            self.assertEqual(engine.check("hicistes", "es", CheckOptions(include_spelling=False)), [])

            matches = engine.check(
                "LA semana pasada no vino.",
                "es",
                CheckOptions(exclude_rules=["MAYUSCULAS_INICIO_FRASE"]),
            )
            self.assertEqual(matches, [])

            matches = engine.check(
                "Os can está no prado.",
                "gl",
                CheckOptions(max_suggestions=1),
            )
            self.assertTrue(matches)
            self.assertEqual(len(matches[0].suggestions), 1)

            rule = engine.rule("gl", "GENERAL_NUMBER_AGREEMENT_ERRORS")
            self.assertIsNotNone(rule)
            matches = engine.check(
                "Os can está no prado.",
                "gl",
                CheckOptions(exclude_categories=[rule.category_id]),
            )
            self.assertEqual(matches, [])
            matches = engine.check(
                "Os can está no prado.",
                "gl",
                CheckOptions(categories=[rule.category_id]),
            )
            self.assertTrue(matches)

            with self.assertRaises(LanguageError) as ctx:
                engine.check("LA semana pasada no vino.", "es", CheckOptions(max_text_bytes=5))
            self.assertEqual(ctx.exception.status, -8)

            matches = engine.check_sentence("LA semana pasada no vino.", "es")
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "MAYUSCULAS_INICIO_FRASE")

    def test_public_speller(self):
        with Engine() as engine:
            engine.load_language("es")
            engine.load_language("gl")
            speller = engine.speller("es")
            self.assertFalse(speller.check("casa"))
            self.assertTrue(speller.check("casaa"))
            self.assertIn("hiciste", speller.suggest("hicistes", 5))
            self.assertLessEqual(len(speller.suggest("hicistes", 1)), 1)

            speller.add_word("zxxqwe")
            self.assertFalse(speller.check("zxxqwe"))
            speller.remove_word("zxxqwe")
            self.assertTrue(speller.check("zxxqwe"))

            speller.add_ignore_word("zzzignore")
            self.assertFalse(speller.check("zzzignore"))
            speller.remove_ignore_word("zzzignore")
            self.assertTrue(speller.check("zzzignore"))

            speller.add_prohibit_word("casa")
            self.assertTrue(speller.check("casa"))
            speller.remove_prohibit_word("casa")
            self.assertFalse(speller.check("casa"))

    def test_load_speller(self):
        with Engine() as engine:
            engine.load_speller("es")
            speller = engine.speller("es")
            speller.add_word("zxxqwe")
            self.assertTrue(speller.check("casaa"))
            self.assertFalse(engine.languages()[0].features & FEATURE_GRAMMAR)
            with self.assertRaises(LanguageError):
                engine.check("LA semana pasada no vino.", "es")
            engine.load_language("es")
            self.assertEqual(len(engine.check("LA semana pasada no vino.", "es")), 1)
            self.assertFalse(speller.check("zxxqwe"))

    def test_hunspell_speller(self):
        with Engine() as engine:
            self.assertTrue(engine.has_speller("es"))
            self.assertFalse(engine.has_speller("xx"))
            engine.load_language("gl")
            if not engine.has_speller("gl"):
                with self.assertRaises(LanguageError) as ctx:
                    engine.speller("gl")
                self.assertEqual(ctx.exception.status, -9)
                self.skipTest("needs libhunspell")
            speller = engine.speller("gl")
            self.assertFalse(speller.check("cidade"))
            self.assertTrue(speller.check("cidadde"))
            self.assertIn("cidade", speller.suggest("cidadde"))

    def test_system_dictionaries_and_user_dictionary(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "xx_XX.aff"), "w", encoding="utf-8") as f:
                f.write("SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n")
            with open(os.path.join(tmp, "xx_XX.dic"), "w", encoding="utf-8") as f:
                f.write("3\nhola\ncasa\nlibro\n")
            old = os.environ.get("LIBLANGUAGE_HUNSPELL_PATH")
            os.environ["LIBLANGUAGE_HUNSPELL_PATH"] = tmp
            try:
                with Engine() as engine:
                    if not engine.has_speller("xx-XX"):
                        self.skipTest("needs libhunspell")
                    info = {language.code: language for language in engine.available()}["xx-XX"]
                    self.assertEqual(info.features, FEATURE_SPELLING)
                    self.assertEqual(info, engine.find_available("xx_xx"))
                    self.assertTrue(engine.is_installed("xx-XX"))
                    engine.load_language("xx_XX")
                    speller = engine.speller("xx-XX")
                    self.assertFalse(speller.check("hola"))
                    self.assertTrue(speller.check("holaa"))
                    self.assertIn("hola", speller.suggest("holaa", 3))
                    matches = engine.check("hola holaa", "xx-XX")
                    self.assertEqual([m.rule_id for m in matches], ["HUNSPELL_RULE"])
                    self.assertEqual(matches[0].text, "holaa")
                    self.assertTrue(engine.languages()[0].features & FEATURE_SPELLING)

                    with self.assertRaises(LanguageError) as err:
                        speller.set_user_dictionary(tmp)
                    self.assertEqual(err.exception.status, -12)
                    user_path = os.path.join(tmp, "user.dic")
                    with open(user_path, "w", encoding="utf-8") as f:
                        f.write("# comment\n\npreloaded\n")
                    speller.set_user_dictionary(user_path)
                    self.assertFalse(speller.check("preloaded"))
                    speller.add_word("zzadded")
                    self.assertEqual(speller.user_words(), ("preloaded", "zzadded"))
                    self.assertFalse(speller.check("zzadded"))
                with Engine() as engine:
                    engine.load_language("xx-XX")
                    speller = engine.speller("xx-XX")
                    speller.set_user_dictionary(user_path)
                    self.assertFalse(speller.check("preloaded"))
                    self.assertFalse(speller.check("zzadded"))
                    speller.remove_word("preloaded")
                    self.assertTrue(speller.check("preloaded"))

                # Regional locale: base Spanish grammar + exact system dictionary.
                for name, entries in (("es_AR", ("hola", "zzarg")), ("es_ES", ("hola", "zzesp"))):
                    with open(os.path.join(tmp, name + ".aff"), "w", encoding="utf-8") as f:
                        f.write("SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n")
                    with open(os.path.join(tmp, name + ".dic"), "w", encoding="utf-8") as f:
                        f.write(f"{len(entries)}\n" + "\n".join(entries) + "\n")
                with Engine() as engine:
                    engine.load_language("es_AR")
                    info = engine.languages()[0]
                    self.assertEqual((info.code, info.name, info.locale), ("es-AR", "Spanish", "es-AR"))
                    self.assertGreater(info.rule_count, 1000)
                    self.assertIsNotNone(engine.rule("es-AR", "SUJETO_VERBO_NUMERO"))
                    matches = engine.check(
                        "Los niños juega.", "es-AR", CheckOptions(rules=["SUJETO_VERBO_NUMERO"])
                    )
                    self.assertEqual(len(matches), 1)
                    speller = engine.speller("es-AR")
                    self.assertFalse(speller.check("hola"))
                    self.assertTrue(speller.check("holaa"))
                    self.assertFalse(speller.check("zzarg"))
                    self.assertTrue(speller.check("zzesp"))
                with Engine() as engine:
                    engine.load_language("es_ES")
                    speller = engine.speller("es-ES")
                    self.assertFalse(speller.check("casa"))
                    self.assertTrue(speller.check("zzesp"))
            finally:
                if old is None:
                    os.environ.pop("LIBLANGUAGE_HUNSPELL_PATH", None)
                else:
                    os.environ["LIBLANGUAGE_HUNSPELL_PATH"] = old

            # User dictionary directory helpers with a curated language.
            with tempfile.TemporaryDirectory() as user_dir:
                with Engine(user_dictionary_dir=user_dir) as engine:
                    engine.load_language("es")
                    speller = engine.speller("es")
                    speller.add_word("zzpersonal")
                    self.assertFalse(speller.check("zzpersonal"))
                    self.assertEqual(speller.user_words(), ("zzpersonal",))
                    user_file = os.path.join(user_dir, "es.dic")
                    self.assertTrue(os.path.isfile(user_file))
                    with open(user_file, encoding="utf-8") as f:
                        self.assertEqual(f.read().splitlines(), ["zzpersonal"])
                with Engine(user_dictionary_dir=user_dir) as engine:
                    engine.load_language("es")
                    speller = engine.speller("es")
                    self.assertEqual(speller.user_words(), ("zzpersonal",))
                    self.assertFalse(speller.check("zzpersonal"))
                    speller.remove_word("zzpersonal")
                    self.assertTrue(speller.check("zzpersonal"))



    def test_analysis_and_unload(self):
        with Engine() as engine:
            engine.load_language("es")
            analysis = engine.analyze("El niño Capitulo 3. Otra frase.", "es")
            self.assertEqual(len(analysis.sentences), 2)
            self.assertGreaterEqual(len(analysis.tokens), 5)
            first = analysis.tokens[0]
            self.assertEqual(first.text, "El")
            self.assertTrue(first.sentence_start)
            self.assertEqual(first.sentence_index, 0)
            cap = next(t for t in analysis.tokens if t.text == "Capitulo")
            self.assertEqual((cap.start, cap.end), (9, 17))
            self.assertEqual(cap.column, 9)
            self.assertTrue(any(r.pos for r in cap.readings))
            self.assertEqual(engine.diagnostics("es"), [])

            engine.unload_language("es")
            with self.assertRaises(LanguageError) as ctx:
                engine.check("Hola.", "es")
            self.assertEqual(ctx.exception.status, -4)



    def test_user_rules_file(self):
        xml = """<?xml version="1.0" encoding="UTF-8"?>
<rules>
 <category id="USER_CAT" name="User rules">
  <rule id="USER_RULE" name="User rule">
   <pattern><token>foo</token><token>bar</token></pattern>
   <message>Use <suggestion>baz</suggestion>.</message>
  </rule>
 </category>
</rules>
"""
        with tempfile.NamedTemporaryFile("w", suffix=".xml", delete=False, encoding="utf-8") as f:
            f.write(xml)
            path = f.name
        try:
            with Engine() as engine:
                engine.load_language("gl")
                before = len(engine.rules("gl"))
                engine.load_rules_file("gl", path)
                self.assertEqual(len(engine.rules("gl")), before + 1)
                self.assertIsNotNone(engine.rule("gl", "USER_RULE"))
                matches = engine.check("foo bar", "gl", CheckOptions(rules=["USER_RULE"]))
                self.assertEqual(len(matches), 1)
                self.assertEqual(matches[0].suggestions, ("baz",))
        finally:
            os.unlink(path)



    def test_english_avsan_rule(self):
        with Engine() as engine:
            engine.load_language("en")
            rule = engine.rule("en", "EN_A_VS_AN")
            self.assertIsNotNone(rule)
            self.assertEqual(rule.category_id, "MISC")
            matches = engine.check("This is an test.", "en", CheckOptions(rules=["EN_A_VS_AN"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end), (8, 10))
            self.assertEqual(matches[0].suggestions, ("a",))
            self.assertEqual(matches[0].short_message, "Wrong article")
            matches = engine.check("The train arrived a hour ago.", "en",
                                   CheckOptions(rules=["EN_A_VS_AN"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("an",))
            self.assertEqual(engine.check("This is a university and an hour.", "en",
                                          CheckOptions(rules=["EN_A_VS_AN"])), [])
            self.assertEqual(engine.check("This is an test.", "en",
                                          CheckOptions(exclude_rules=["EN_A_VS_AN"])), [])



    def test_english_variants(self):
        with Engine() as engine:
            for code, rule_id, wrong, right in [
                ("en-US", "MORFOLOGIK_RULE_EN_US", "colour", "color"),
                ("en-GB", "MORFOLOGIK_RULE_EN_GB", "color", "colour"),
                ("en-CA", "MORFOLOGIK_RULE_EN_CA", "color", "colour"),
            ]:
                engine.load_language(code)
                matches = engine.check(f"This is {wrong} here.", code,
                                       CheckOptions(rules=[rule_id]))
                self.assertEqual(len(matches), 1)
                self.assertEqual(matches[0].suggestions, (right,))
                speller = engine.speller(code)
                self.assertTrue(speller.check(wrong))
                self.assertEqual(speller.suggest(wrong, 3)[0], right)
            self.assertEqual(engine.check("The colour is nice and I organise things.", "en-GB",
                                          CheckOptions(rules=["MORFOLOGIK_RULE_EN_GB"])), [])
            self.assertIsNotNone(engine.rule("en-GB", "OXFORD_SPELLING_Z_NOT_S"))
            self.assertIsNone(engine.rule("en-US", "OXFORD_SPELLING_Z_NOT_S"))
            self.assertIsNotNone(engine.rule("en-US", "ON_A_WHOLE_ANOTHER"))
            oxford = engine.check("I love organise things.", "en-GB",
                                  CheckOptions(rules=["OXFORD_SPELLING_Z_NOT_S"]))
            self.assertEqual(len(oxford), 1)
            self.assertEqual(oxford[0].suggestions, ("organize",))



    def test_english_word_coherency(self):
        with Engine() as engine:
            engine.load_language("en-US")
            rule = engine.rule("en-US", "EN_WORD_COHERENCY")
            self.assertIsNotNone(rule)
            self.assertEqual(rule.category_id, "MISC")
            matches = engine.check(
                "The colour is nice.\nThe color is nice.\nI love organise.\nI love organize.\n",
                "en-US", CheckOptions(rules=["EN_WORD_COHERENCY"]),
            )
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end), (63, 71))
            self.assertEqual(matches[0].suggestions, ("organise",))
            self.assertIn("('organize' and 'organise')", matches[0].message)
            self.assertEqual(
                engine.check("I love organise and organise again.", "en-US",
                             CheckOptions(rules=["EN_WORD_COHERENCY"])),
                [],
            )
            self.assertEqual(
                engine.check("The archaeology book is here. The archeology book is here.",
                             "en-US", CheckOptions(exclude_rules=["EN_WORD_COHERENCY"])),
                [],
            )



    def test_temp_off_rules(self):
        with Engine() as engine:
            engine.load_language("en-US")
            rule = engine.rule("en-US", "HE_QUESTION")
            self.assertIsNotNone(rule)
            self.assertTrue(rule.default_off)
            text = "he question is whether we can extract whatever equation..."
            matches = engine.check(text, "en-US")
            self.assertNotIn("HE_QUESTION", [m.rule_id.split("[")[0] for m in matches])
            self.assertIn("UPPERCASE_SENTENCE_START", [m.rule_id for m in matches])
            matches = engine.check(text, "en-US",
                                   CheckOptions(rules=["HE_QUESTION"], include_disabled=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id.split("[")[0], "HE_QUESTION")

    def test_english_curated_suggestions(self):
        with Engine() as engine:
            engine.load_language("en-US")
            cases = [
                ("english", ("English",)),
                ("spanish", ("Spanish",)),
                ("Profileration", ("Proliferation",)),
                ("Unecessary", ("Unnecessary",)),
                ("Hongkong", ("Hong Kong",)),
                ("uncompliant", ("non-compliant",)),
                ("Quillbots", ("QuillBot's", "QuillBot")),
                ("tv", ("TV", "to")),
                ("jist", ("just", "gist")),
            ]
            for word, expected in cases:
                matches = engine.check(word, "en-US",
                                       CheckOptions(rules=["MORFOLOGIK_RULE_EN_US"]))
                self.assertEqual(len(matches), 1, word)
                self.assertEqual(matches[0].suggestions, expected, word)
            vox = engine.check("vox", "en-US",
                               CheckOptions(rules=["MORFOLOGIK_RULE_EN_US"]))[0]
            self.assertNotIn("OVH", vox.suggestions)
            self.assertLess(vox.suggestions.index("Vue"),
                            vox.suggestions.index("tvOS"))

    def test_english_suggestion_filter(self):
        import tempfile
        xml = """<?xml version="1.0" encoding="UTF-8"?>
<rules>
 <category id="FILTER_CAT" name="Filter">
  <rule id="FILTER_NT" name="Filter n't">
   <pattern><token>n't</token></pattern>
   <message>msg</message>
   <suggestion>not</suggestion>
   <suggestion>n’t</suggestion>
   <suggestion>n't</suggestion>
   <suggestion> not</suggestion>
  </rule>
  <rule id="FILTER_APOS" name="Filter apostrophe">
   <pattern><token>'</token><token>cause</token></pattern>
   <message>msg</message>
   <suggestion>because</suggestion>
   <suggestion>'because</suggestion>
   <suggestion>’because</suggestion>
   <suggestion> because</suggestion>
  </rule>
 </category>
</rules>
"""
        with tempfile.NamedTemporaryFile("w", suffix=".xml", encoding="utf-8", delete=False) as tf:
            tf.write(xml)
            path = tf.name
        try:
            with Engine() as engine:
                engine.load_language("en-US")
                engine.load_rules_file("en-US", path)
                matches = engine.check_sentence("n't", "en-US",
                                                CheckOptions(rules=["FILTER_NT"]))
                self.assertEqual(len(matches), 1)
                self.assertEqual(matches[0].suggestions,
                                 (" not", "n’t", "n't", "  not"))
                matches = engine.check_sentence("n't", "en-US",
                                                CheckOptions(rules=["FILTER_NT"],
                                                             max_suggestions=1))
                self.assertEqual(matches[0].suggestions, (" not",))
                matches = engine.check_sentence("'cause", "en-US",
                                                CheckOptions(rules=["FILTER_APOS"]))
                self.assertEqual(len(matches), 1)
                self.assertEqual(matches[0].suggestions,
                                 (" because", "'because", "’because"))
        finally:
            import os
            os.unlink(path)

    def test_overlap_priority(self):
        with Engine() as engine:
            engine.load_language("es")
            opts = CheckOptions(rules=["DIACRITICS_01", "DIACRITICS_02"])
            matches = engine.check("Capitulo 3.", "es", opts)
            self.assertEqual([m.rule_id for m in matches], ["DIACRITICS_02[3]"])
            matches = engine.check("Capitulo 3.", "es",
                                   CheckOptions(rules=["DIACRITICS_01", "DIACRITICS_02"],
                                                keep_overlapping_matches=True))
            self.assertEqual([m.rule_id for m in matches],
                             ["DIACRITICS_01[2]", "DIACRITICS_02[3]"])
            self.assertEqual(engine.rule("es", "DIACRITICS_01").priority, 0)
            self.assertEqual(engine.rule("es", "MORFOLOGIK_RULE_ES").priority, 0)

    def test_generic_native_rules(self):
        with Engine() as engine:
            engine.load_language("es")
            matches = engine.check("Hola.. Fin,,", "es",
                                   CheckOptions(rules=["DOUBLE_PUNCTUATION"]))
            self.assertEqual(len(matches), 2)
            self.assertEqual(matches[0].suggestions, (".", "…"))
            self.assertEqual(matches[1].suggestions, (",",))
            matches = engine.check("Hola  mundo.", "es", CheckOptions(rules=["WHITESPACE_RULE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (" ",))
            self.assertEqual((matches[0].start, matches[0].end), (4, 6))
            matches = engine.check("hola mundo.", "es",
                                   CheckOptions(rules=["UPPERCASE_SENTENCE_START"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Hola",))
            self.assertEqual(engine.check("Hola mundo.", "es",
                                          CheckOptions(rules=["UPPERCASE_SENTENCE_START"])), [])
            self.assertIsNone(engine.rule("es", "SENTENCE_WHITESPACE"))
            engine.load_language("en-US")
            matches = engine.check("Hola.Adiós.", "en-US",
                                   CheckOptions(rules=["SENTENCE_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (" Adiós",))
            self.assertEqual(engine.check("Hola. Adiós.", "en-US",
                                          CheckOptions(rules=["SENTENCE_WHITESPACE"])), [])
            matches = engine.check("Hola , mundo.", "es",
                                   CheckOptions(rules=["COMMA_PARENTHESIS_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (",",))
            matches = engine.check("Hola,mundo.", "en-US",
                                   CheckOptions(rules=["COMMA_PARENTHESIS_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (", mundo",))
            self.assertEqual(engine.check("Hola, mundo. (Hola)", "en-US",
                                          CheckOptions(rules=["COMMA_PARENTHESIS_WHITESPACE"])), [])
            para = engine.check("Hello world. Another sentence\n\nThird sentence", "en-US",
                                CheckOptions(rules=["PUNCTUATION_PARAGRAPH_END"], include_picky=True))
            self.assertEqual(len(para), 1)
            self.assertEqual(para[0].suggestions[0], "sentence.")
            self.assertEqual(len(para[0].suggestions), 6)



    def test_romanian(self):
        with Engine() as engine:
            engine.load_language("ro")
            matches = engine.check("Noi am încercat să îl configuram cât mai bine.", "ro",
                                   CheckOptions(rules=["SA_IL_AJUTA[1]"]))
            self.assertEqual(len(matches), 1)
            self.assertIn("configurați", matches[0].suggestions)
            self.assertIn("configurăm", matches[0].suggestions)
            self.assertIsNotNone(engine.rule("ro", "MORFOLOGIK_RULE_RO_RO"))
            self.assertIsNotNone(engine.rule("ro", "COMMA_PARENTHESIS_WHITESPACE"))
            self.assertIsNone(engine.rule("ro", "SENTENCE_WHITESPACE"))
            speller = engine.speller("ro")
            self.assertFalse(speller.check("propoziție"))
            self.assertTrue(speller.check("propozitie"))
            self.assertIn("propoziție", speller.suggest("propozitie", 5))
            matches = engine.check("stiri", "ro",
                                   CheckOptions(rules=["MORFOLOGIK_RULE_RO_RO"]))
            self.assertEqual(len(matches), 1)
            self.assertIn("știri", matches[0].suggestions)
            self.assertIn("Siri", matches[0].suggestions)




    def test_french(self):
        with Engine() as engine:
            engine.load_language("fr")
            self.assertIsNotNone(engine.rule("fr", "FR_SPELLING_RULE"))
            self.assertEqual(engine.rule("fr", "FR_SPELLING_RULE").category_name,
                             "Faute de frappe possible")
            self.assertIsNotNone(engine.rule("fr", "PRONSUJ_NONVERBE[60]"))
            matches = engine.check("Il pas président.", "fr",
                                   CheckOptions(rules=["PRONSUJ_NONVERBE[60]"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].text, "pas")
            self.assertEqual(matches[0].suggestions, ("N'a", "N'est"))
            matches = engine.check("Cela ce passe sous la table.", "fr",
                                   CheckOptions(rules=["CE_SE[11]"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("se",))
            matches = engine.check("Pour l'étudiant ou étudiante.", "fr",
                                   CheckOptions(rules=["ECRITURE_INCLUSIVE[1]"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions,
                             ("étudiante ou étudiant", "étudiant·e"))
            matches = engine.check("Bonjour, je suis etudiant.", "fr",
                                   CheckOptions(rules=["FR_SPELLING_RULE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].category_id, "TYPOS")
            self.assertIn("étudiant", matches[0].suggestions)
            speller = engine.speller("fr")
            self.assertFalse(speller.check("étudiant"))
            self.assertTrue(speller.check("etudiant"))
            self.assertIn("étudiant", speller.suggest("etudiant", 5))

    def test_french_native_rules(self):
        with Engine() as engine:
            engine.load_language("fr")
            for rule in [
                "COMMA_PARENTHESIS_WHITESPACE", "DOUBLE_PUNCTUATION", "WHITESPACE_RULE",
                "UPPERCASE_SENTENCE_START", "SENTENCE_WHITESPACE", "UNPAIRED_BRACKETS",
                "TOO_LONG_SENTENCE", "TOO_LONG_PARAGRAPH", "FR_SIMPLE_REPLACE_SIMPLE",
                "FR_COMPOUNDS", "FR_REPEATEDWORDS", "FRENCH_WHITESPACE",
                "FRENCH_WHITESPACE_STRICT",
            ]:
                self.assertIsNotNone(engine.rule("fr", rule), rule)
            self.assertEqual(engine.rule("fr", "TOO_LONG_PARAGRAPH").default_off, True)
            self.assertEqual(engine.rule("fr", "TOO_LONG_PARAGRAPH").picky, True)
            self.assertEqual(engine.rule("fr", "FRENCH_WHITESPACE_STRICT").default_off, True)
            self.assertEqual(engine.rule("fr", "FRENCH_WHITESPACE").default_off, False)
            self.assertEqual(engine.rule("fr", "TOO_LONG_SENTENCE").name,
                             "Lisibilité\u00A0: la phrase contient plus de 40 mots")
            self.assertEqual(engine.rule("fr", "TOO_LONG_PARAGRAPH").name,
                             "Lisibilité : le paragraphe contient plus de 220 mots")

            matches = engine.check("Bonjour , monde.", "fr",
                                   CheckOptions(rules=["COMMA_PARENTHESIS_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].text, " ,")
            self.assertEqual(matches[0].suggestions, (",",))
            self.assertEqual(matches[0].message,
                             "Insérez une espace après la virgule et non avant.")

            matches = engine.check("Oui.. non.", "fr",
                                   CheckOptions(rules=["DOUBLE_PUNCTUATION"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (".", "…"))

            matches = engine.check("x\r\n  y", "fr",
                                   CheckOptions(rules=["WHITESPACE_RULE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end, matches[0].text), (3, 5, "  "))
            self.assertEqual(matches[0].suggestions, (" ",))
            matches = engine.check("x\n\n  y", "fr",
                                   CheckOptions(rules=["WHITESPACE_RULE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end), (3, 5))
            matches = engine.check("x\n\t  y", "fr",
                                   CheckOptions(rules=["WHITESPACE_RULE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end), (3, 5))
            self.assertEqual(matches[0].suggestions, (" ",))
            self.assertEqual(engine.check("x\n\t y", "fr",
                                          CheckOptions(rules=["WHITESPACE_RULE"])), [])

            matches = engine.check("bonjour. monde.", "fr",
                                   CheckOptions(rules=["UPPERCASE_SENTENCE_START"]))
            self.assertEqual(len(matches), 2)
            self.assertEqual(matches[0].suggestions, ("Bonjour",))
            self.assertEqual(matches[0].short_message, "Majuscules")

            matches = engine.check("Bonjour!Monde.", "fr",
                                   CheckOptions(rules=["SENTENCE_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, (" Monde",))

            matches = engine.check("Bonjour monde).", "fr",
                                   CheckOptions(rules=["UNPAIRED_BRACKETS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].text, ")")
            self.assertIn("« ( »", matches[0].message)

            long_sentence = " ".join(["mot"] * 45) + "."
            matches = engine.check(long_sentence, "fr",
                                   CheckOptions(rules=["TOO_LONG_SENTENCE"],
                                                include_picky=True))
            self.assertEqual(len(matches), 1)
            self.assertIn("plus de 40 mots", matches[0].message)

            long_paragraph = " ".join(["mot"] * 230) + "."
            opts = CheckOptions(rules=["TOO_LONG_PARAGRAPH"], include_picky=True)
            self.assertEqual(engine.check(long_paragraph, "fr", opts), [])
            opts = CheckOptions(rules=["TOO_LONG_PARAGRAPH"], include_picky=True,
                                include_disabled=True)
            matches = engine.check(long_paragraph, "fr", opts)
            self.assertEqual(len(matches), 1)
            self.assertIn("plus de 220 mots", matches[0].message)

            matches = engine.check("jai un problème.", "fr",
                                   CheckOptions(rules=["FR_SIMPLE_REPLACE_SIMPLE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "FR_SIMPLE_REPLACE_SIMPLE_JAI")
            self.assertEqual(matches[0].suggestions, ("j'ai",))
            self.assertEqual(matches[0].message, "Vouliez-vous dire « j'ai » ?")
            self.assertEqual(matches[0].short_message, "Mot incorrect")
            matches = engine.check("ca va.", "fr",
                                   CheckOptions(rules=["FR_SIMPLE_REPLACE_SIMPLE"]))
            self.assertEqual(matches[0].suggestions, ("ça", "CA"))
            self.assertEqual(engine.check("CA va.", "fr",
                                          CheckOptions(rules=["FR_SIMPLE_REPLACE_SIMPLE"])), [])

            matches = engine.check("C'est pile poil.", "fr",
                                   CheckOptions(rules=["FR_COMPOUNDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "FR_COMPOUNDS_PILE_POIL")
            self.assertEqual(matches[0].suggestions, ("pile-poil",))
            matches = engine.check("Pile poil.", "fr",
                                   CheckOptions(rules=["FR_COMPOUNDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "FR_COMPOUNDS_PILE_POIL")
            self.assertEqual((matches[0].start, matches[0].end), (0, 9))
            self.assertEqual(matches[0].suggestions, ("Pile-poil",))
            matches = engine.check("Primo accédant.", "fr",
                                   CheckOptions(rules=["FR_COMPOUNDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "FR_COMPOUNDS_PRIMO_ACCÉDANT")
            self.assertEqual((matches[0].start, matches[0].end),
                             (0, len("Primo accédant".encode())))
            matches = engine.check("Argelès Gazost.", "fr",
                                   CheckOptions(rules=["FR_COMPOUNDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "FR_COMPOUNDS_ARGELÈS_GAZOST")
            self.assertEqual((matches[0].start, matches[0].end),
                             (0, len("Argelès Gazost".encode())))
            self.assertEqual(matches[0].suggestions, ("Argelès-Gazost",))

            matches = engine.check("Il a notamment raison. Elle a notamment tort.", "fr",
                                   CheckOptions(rules=["FR_REPEATEDWORDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].text, "notamment")
            self.assertEqual(matches[0].short_message, "Style : Mot répété")
            self.assertEqual(matches[0].suggestions[0], "particulièrement")
            self.assertEqual(len(matches[0].suggestions), 5)

            matches = engine.check("Bonjour?", "fr", CheckOptions(rules=["FRENCH_WHITESPACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Bonjour\u202F?",))
            matches = engine.check("Bonjour:", "fr", CheckOptions(rules=["FRENCH_WHITESPACE"]))
            self.assertEqual(matches[0].suggestions, ("Bonjour\u00A0:",))
            matches = engine.check("«Bonjour»", "fr", CheckOptions(rules=["FRENCH_WHITESPACE"]))
            self.assertEqual(matches[0].suggestions, ("«\u00A0Bonjour\u00A0»",))
            for text in ("Bonjour ?", "http://example.com", "12:30", "Bonjour :-)",
                         "Bonjour :d", "x:-d", "AA:BB:CC", "Aa:Bb:Cc", "snews:foo"):
                self.assertEqual(engine.check(text, "fr",
                                              CheckOptions(rules=["FRENCH_WHITESPACE"])), [])

            strict = CheckOptions(rules=["FRENCH_WHITESPACE_STRICT"], include_picky=True,
                                  include_disabled=True)
            matches = engine.check("Bonjour ?", "fr", strict)
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("\u202F?",))
            self.assertEqual(engine.check("Bonjour\u202F?", "fr", strict), [])
            self.assertEqual(engine.check("Bonjour?", "fr", strict), [])
            self.assertEqual(engine.check(":d", "fr", strict), [])
            self.assertEqual(engine.check("x :d", "fr", strict), [])

    def test_new_java_rules(self):
        with Engine() as engine:
            for lang, rule in [
                ("gl", "HUNSPELL_RULE"), ("da", "HUNSPELL_RULE"),
                ("it", "MORFOLOGIK_RULE_IT_IT"), ("sk", "MORFOLOGIK_RULE_SK_SK"),
                ("es", "ES_SIMPLE_REPLACE_SIMPLE"), ("es", "ES_REPEATEDWORDS"),
                ("en", "EN_SPECIFIC_CASE"), ("en", "METRIC_UNITS_EN_US"),
                ("en", "READABILITY_RULE_SIMPLE"), ("ro", "RO_SIMPLE_REPLACE"),
            ]:
                engine.load_language(lang)
                self.assertIsNotNone(engine.rule(lang, rule), f"{lang}:{rule}")

            matches = engine.check("El fútsal es bueno.", "es",
                                   CheckOptions(rules=["ES_SIMPLE_REPLACE_SIMPLE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].rule_id, "ES_SIMPLE_REPLACE_SIMPLE_FÚTSAL")
            self.assertEqual(matches[0].suggestions, ("futsal",))

            matches = engine.check("Qué pasa?", "es", CheckOptions(rules=["ES_QUESTION_MARK"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("¿Qué",))

            matches = engine.check("I really like Harry potter.", "en",
                                   CheckOptions(rules=["EN_SPECIFIC_CASE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Harry Potter",))

            matches = engine.check("I drove 5 miles.", "en",
                                   CheckOptions(rules=["METRIC_UNITS_EN_US"], include_picky=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "5 miles (ca. 8 km)")

            matches = engine.check("česko slovenský", "sk",
                                   CheckOptions(rules=["SK_COMPOUNDS"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("česko-slovenský",))

            matches = engine.check("întâiei", "ro",
                                   CheckOptions(rules=["RO_SIMPLE_REPLACE"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Întâii",))

            # Hunspell suggestions depend on the loaded libhunspell version, so
            # only assert the match when the optional backend is available.
            matches = engine.check("casaa", "gl", CheckOptions(rules=["HUNSPELL_RULE"]))
            if matches:
                self.assertEqual(matches[0].rule_id, "HUNSPELL_RULE")
                self.assertIn("casa", matches[0].suggestions)


    def test_style_repeated_rules(self):
        with Engine() as engine:
            engine.load_language("es")
            engine.load_language("en")
            self.assertIsNotNone(engine.rule("es", "REP_REVISAR"))
            self.assertIsNotNone(engine.rule("en", "REP_THANK_YOU_FOR"))

            matches = engine.check("La renta per capita.", "es",
                                   CheckOptions(rules=["PER_CAPITA"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("per cápita",))

            text = "Debemos revisar todo. Vamos a revisar otra vez. Hay que revisar al final."
            matches = engine.check(text, "es",
                                   CheckOptions(rules=["REP_REVISAR"], include_picky=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual((matches[0].start, matches[0].end), (56, 63))
            self.assertEqual(matches[0].suggestions, ("comprobar", "verificar"))
            matches = engine.check("Debemos revisar todo. Vamos a revisar otra vez.", "es",
                                   CheckOptions(rules=["REP_REVISAR"], include_picky=True))
            self.assertEqual(matches, [])

            matches = engine.check("Thank you for your help. Thank you for the gift.", "en",
                                   CheckOptions(rules=["REP_THANK_YOU_FOR"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "I appreciate")

            matches = engine.check("12 soldiers were killed!", "en",
                                   CheckOptions(rules=["SENT_START_NUM"], include_picky=True,
                                                include_disabled=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Twelve",))

            matches = engine.check("Other days, Angela is not chosen by Sam.", "en",
                                   CheckOptions(rules=["PASSIVE_VOICE_SIMPLE"], include_picky=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("Sam does not choose Angela",))

            matches = engine.check('Hello," said Bob.', "en",
                                   CheckOptions(rules=["COMMA_PARENTHESIS_WHITESPACE"]))
            self.assertEqual(matches, [])

    def test_lt68_native_updates(self):
        with Engine() as engine:
            engine.load_language("en")
            engine.load_language("es")
            matches = engine.check(
                "The massage had an error.", "en",
                CheckOptions(rules=["ENGLISH_WRONG_WORD_IN_CONTEXT"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("message",))

            matches = engine.check(
                "INFLIGIÓ una multa.", "es",
                CheckOptions(rules=["SPANISH_WRONG_WORD_IN_CONTEXT"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("INFRINGIÓ",))

            self.assertEqual(engine.check(
                "heylogin is a service.", "en",
                CheckOptions(rules=["UPPERCASE_SENTENCE_START"])), [])
            self.assertEqual(engine.check(
                "Hello world. Visit https://example.com/very/long/path", "en",
                CheckOptions(rules=["PUNCTUATION_PARAGRAPH_END"], include_picky=True)), [])
            self.assertEqual(engine.check(
                "I visited Bora Bora last year.", "en",
                CheckOptions(rules=["ENGLISH_WORD_REPEAT_RULE"])), [])

            matches = engine.check(
                "european", "en", CheckOptions(rules=["MORFOLOGIK_RULE_EN_US"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "European")
            matches = engine.check(
                "forseeable", "en", CheckOptions(rules=["MORFOLOGIK_RULE_EN_US"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions[0], "foreseeable")

            matches = engine.check(
                "This is a unimportant detail.", "en",
                CheckOptions(rules=["EN_A_VS_AN"]))
            self.assertEqual(len(matches), 1)
            self.assertEqual(matches[0].suggestions, ("an",))

    def test_picky_rules(self):
        with Engine() as engine:
            engine.load_language("es")
            engine.load_language("en")
            rule = engine.rule("es", "DOBLE_ESPACIO")
            self.assertIsNotNone(rule)
            self.assertTrue(rule.picky)
            self.assertFalse(engine.rule("es", "MAYUSCULAS_INICIO_FRASE").picky)
            self.assertTrue(engine.rule("en", "PUNCTUATION_PARAGRAPH_END").picky)
            opts = CheckOptions(rules=["DOBLE_ESPACIO"])
            self.assertEqual(engine.check("Esto es una  frase.", "es", opts), [])
            matches = engine.check("Esto es una  frase.", "es",
                                   CheckOptions(rules=["DOBLE_ESPACIO"], include_picky=True))
            self.assertEqual(len(matches), 1)
            self.assertEqual(engine.check("Distance 5km.", "en",
                                          CheckOptions(rules=["UNIT_SPACE[1]"])), [])
            matches = engine.check("Distance 5km.", "en",
                                   CheckOptions(rules=["UNIT_SPACE[1]"], include_picky=True))
            self.assertEqual(len(matches), 1)

    def test_spans(self):
        with Engine() as engine:
            engine.load_language("es")
            text = "Sí: si x^2 + y_1 > 0, entonces los solución x es positiva."
            data = text.encode("utf-8")
            formulas = [Span(data.index(f), data.index(f) + len(f)) for f in (b"x^2 + y_1 > 0", b"x es")]
            formulas[1] = Span(formulas[1].start, formulas[1].start + 1)
            matches = engine.check(text, "es", CheckOptions(spans=formulas))
            self.assertEqual([(m.text, m.suggestions) for m in matches],
                             [("los solución", ("la solución", "las soluciones"))])
            self.assertEqual(matches[0].start, data.index("los solución".encode("utf-8")))
            note = "La temperatura1 aumentan con el tiempo."
            matches = engine.check(note, "es", CheckOptions(spans=[Span(14, 15, SPAN_HIDDEN)]))
            self.assertEqual([m.text for m in matches], ["aumentan"])
            with self.assertRaises(LanguageError):
                engine.check(text, "es", CheckOptions(spans=[Span(5, 5)]))
            with self.assertRaises(ValueError):
                engine.check(text, "es", CheckOptions(spans=[Span(-1, 5)]))


if __name__ == "__main__":
    unittest.main()
