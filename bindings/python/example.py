#!/usr/bin/env python3
"""Small demonstration of the liblanguage Python bindings."""

from liblanguage import CheckOptions, Engine


def main() -> None:
    with Engine() as engine:
        engine.load_language("es")
        engine.load_language("gl")
        engine.load_language("it")
        engine.load_language("en")

        print("Spanish:")
        for match in engine.check("LA semana pasada no vino.", "es"):
            print(
                f"  {match.rule_id}: {match.text!r} -> {', '.join(match.suggestions)}"
            )

        print("Spanish (single rule, multibyte offsets):")
        opts = CheckOptions(rules=["DIACRITICS_01"])
        for match in engine.check("El niño Capitulo 3.", "es", opts):
            print(
                f"  {match.rule_id}: {match.text!r} bytes=[{match.start}:{match.end}] "
                f"line={match.line} column={match.column} suggestions={match.suggestions}"
            )

        print("Galician:")
        for match in engine.check("Os can está no prado.", "gl"):
            print(
                f"  {match.rule_id}: {match.text!r} -> {', '.join(match.suggestions)}"
            )

        print("Italian:")
        for match in engine.check("Lunedì 7 ottobre 2014", "it"):
            print(f"  {match.rule_id}: {match.text!r} -> {match.message}")

        print("English:")
        for match in engine.check("He don't like fish.", "en"):
            print(
                f"  {match.rule_id}: {match.text!r} -> {', '.join(match.suggestions)}"
            )


if __name__ == "__main__":
    main()
