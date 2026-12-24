"""Python bindings for liblanguage (ctypes).

The module wraps the public C API from ``include/liblanguage/liblanguage.h``.
Load the shared library built by CMake (``liblanguage.so`` / ``.dylib`` /
``language.dll``) and create an :class:`Engine`:

    from liblanguage import Engine, CheckOptions

    with Engine() as engine:
        engine.load_language("es")
        for match in engine.check("LA semana pasada no vino.", "es"):
            print(match.rule_id, match.text, match.suggestions)

Library lookup order:
1. explicit ``library_path`` argument;
2. ``LIBLANGUAGE_LIBRARY`` environment variable;
3. ``build/liblanguage.so`` (or platform equivalent) relative to the source tree;
4. the system loader via ``ctypes.util.find_library``.

Language data lookup: ``data_dir=None`` lets the C library use its compiled-in
defaults (``LL_DATA_DIR`` / ``LL_DATA_ROOT``). Set ``data_root`` on the engine
(or ``LIBLANGUAGE_DATA_ROOT``) to resolve ``<data_root>/<lang_code>`` from
Python instead.

``Engine.available()`` lists what can be loaded here. System Hunspell
dictionaries can be loaded as spelling-only languages with
``engine.load_language(code)``; set ``LIBLANGUAGE_HUNSPELL_PATH`` to override
the search path. User dictionaries are optional UTF-8 word-per-line files:
use ``speller.set_user_dictionary(path)`` or ``Engine(user_dictionary_dir=...)``.
"""

from __future__ import annotations

import ctypes
import ctypes.util
import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

__all__ = [
    "Analysis",
    "AnalysisSentence",
    "AnalysisToken",
    "CategoryInfo",
    "CheckOptions",
    "Engine",
    "LanguageError",
    "LanguageInfo",
    "Match",
    "RuleInfo",
    "SPAN_HIDDEN",
    "SPAN_OBJECT",
    "Span",
    "Speller",
    "TokenReading",
    "Diagnostic",
    "supported_languages",
    "version",
    "__version__",
]

__version__ = "0.6.0"
_ABI_VERSION = 1


class LanguageError(RuntimeError):
    """Raised when liblanguage reports an error or cannot be loaded.

    ``status`` is the negative C status code from the last call, when available
    (for example ``-3`` for an unsupported language and ``-11`` for a language
    whose data is not installed).
    """

    def __init__(self, message: str, status: int | None = None) -> None:
        super().__init__(message)
        self.status = status


class _LlMatch(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("rule_id", ctypes.c_char_p),
        ("rule_name", ctypes.c_char_p),
        ("category_id", ctypes.c_char_p),
        ("category_name", ctypes.c_char_p),
        ("rule_url", ctypes.c_char_p),
        ("type", ctypes.c_char_p),
        ("message", ctypes.c_char_p),
        ("short_message", ctypes.c_char_p),
        ("from_pos", ctypes.c_size_t),
        ("to_pos", ctypes.c_size_t),
        ("line", ctypes.c_size_t),
        ("column", ctypes.c_size_t),
        ("suggestions", ctypes.POINTER(ctypes.c_char_p)),
        ("suggestion_count", ctypes.c_size_t),
        ("is_spelling", ctypes.c_int),
    ]


class _LlSpan(ctypes.Structure):
    _fields_ = [
        ("from_pos", ctypes.c_size_t),
        ("to_pos", ctypes.c_size_t),
        ("role", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
    ]


class _LlCheckOptions(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("rules", ctypes.POINTER(ctypes.c_char_p)),
        ("rule_count", ctypes.c_size_t),
        ("exclude_rules", ctypes.POINTER(ctypes.c_char_p)),
        ("exclude_rule_count", ctypes.c_size_t),
        ("categories", ctypes.POINTER(ctypes.c_char_p)),
        ("category_count", ctypes.c_size_t),
        ("exclude_categories", ctypes.POINTER(ctypes.c_char_p)),
        ("exclude_category_count", ctypes.c_size_t),
        ("include_disabled", ctypes.c_int),
        ("include_filtered", ctypes.c_int),
        ("include_spelling", ctypes.c_int),
        ("max_suggestions", ctypes.c_size_t),
        ("max_text_bytes", ctypes.c_size_t),
        ("only_rule_full_id", ctypes.c_char_p),
        ("cancel", ctypes.c_void_p),
        ("cancel_user_data", ctypes.c_void_p),
        ("include_picky", ctypes.c_int),
        ("keep_overlapping_matches", ctypes.c_int),
        ("spans", ctypes.POINTER(_LlSpan)),
        ("span_count", ctypes.c_size_t),
        ("span_size", ctypes.c_size_t),
    ]


class _LlLanguageInfo(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("code", ctypes.c_char_p),
        ("name", ctypes.c_char_p),
        ("locale", ctypes.c_char_p),
        ("data_dir", ctypes.c_char_p),
        ("features", ctypes.c_uint32),
        ("reserved2", ctypes.c_uint32),
        ("rule_count", ctypes.c_size_t),
        ("category_count", ctypes.c_size_t),
    ]


class _LlRuleInfo(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("id", ctypes.c_char_p),
        ("full_id", ctypes.c_char_p),
        ("name", ctypes.c_char_p),
        ("category_id", ctypes.c_char_p),
        ("category_name", ctypes.c_char_p),
        ("type", ctypes.c_char_p),
        ("url", ctypes.c_char_p),
        ("filter_class", ctypes.c_char_p),
        ("unsupported", ctypes.c_char_p),
        ("default_off", ctypes.c_int),
        ("is_spelling", ctypes.c_int),
        ("is_regexp", ctypes.c_int),
        ("has_filter", ctypes.c_int),
        ("example_count", ctypes.c_size_t),
        ("picky", ctypes.c_int),
        ("priority", ctypes.c_int),
    ]


class _LlCategoryInfo(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("id", ctypes.c_char_p),
        ("name", ctypes.c_char_p),
        ("type", ctypes.c_char_p),
        ("default_off", ctypes.c_int),
        ("rule_count", ctypes.c_size_t),
    ]


class _LlAnalysisReading(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("token", ctypes.c_char_p),
        ("lemma", ctypes.c_char_p),
        ("pos", ctypes.c_char_p),
    ]


class _LlAnalysisToken(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("text", ctypes.c_char_p),
        ("start", ctypes.c_size_t),
        ("end", ctypes.c_size_t),
        ("line", ctypes.c_size_t),
        ("column", ctypes.c_size_t),
        ("sentence_index", ctypes.c_size_t),
        ("sentence_start", ctypes.c_int),
        ("sentence_end", ctypes.c_int),
        ("reading_count", ctypes.c_size_t),
        ("readings", ctypes.POINTER(_LlAnalysisReading)),
    ]


class _LlAnalysisSentence(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("start", ctypes.c_size_t),
        ("end", ctypes.c_size_t),
        ("token_start", ctypes.c_size_t),
        ("token_count", ctypes.c_size_t),
    ]


class _LlDiagnostic(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("abi_version", ctypes.c_uint32),
        ("reserved", ctypes.c_uint32),
        ("severity", ctypes.c_int),
        ("code", ctypes.c_char_p),
        ("message", ctypes.c_char_p),
        ("rule_id", ctypes.c_char_p),
    ]


# Feature flags (keep in sync with liblanguage.h).
FEATURE_GRAMMAR = 1 << 0
FEATURE_DISAMBIGUATION = 1 << 1
FEATURE_SPELLING = 1 << 2
FEATURE_CHUNKER = 1 << 3
FEATURE_SRX = 1 << 4
FEATURE_MULTITOKEN = 1 << 5
FEATURE_BINARY_PACKS = 1 << 6


SPAN_OBJECT = 1  # it has a place in the sentence: a formula, code, an image
SPAN_HIDDEN = 2  # the sentence reads as if it were not there: a footnote mark


@dataclass(frozen=True)
class Span:
    """A part of the text that is not prose.

    ``start`` and ``end`` are UTF-8 byte offsets, like those of :class:`Match`.
    """

    start: int
    end: int
    role: int = SPAN_OBJECT


@dataclass(frozen=True)
class CheckOptions:
    """Options passed to :meth:`Engine.check` and :meth:`Engine.check_sentence`.

    ``rules`` restricts checking to the given rule ids (base id or full id).
    ``exclude_rules`` removes rules after that whitelist. ``categories`` and
    ``exclude_categories`` filter by category id or name. ``include_disabled``
    enables rules with ``default="off"``. ``include_picky`` enables rules tagged
    ``picky`` (default False, matching LanguageTool ``Level.DEFAULT``).
    ``keep_overlapping_matches`` disables LanguageTool-style overlapping-match
    filtering (default False, matching ``JLanguageTool``'s default
    ``CleanOverlappingFilter``). ``include_spelling`` controls the synthetic spelling rule (default True). ``max_suggestions`` limits the
    suggestions returned per match (0 = unlimited); ``max_text_bytes`` rejects
    larger inputs. ``include_filtered`` and ``only_rule_full_id`` are kept for
    debugging/compatibility. ``spans`` are the parts of the text that are not
    prose, sorted and without overlaps: they are not analyzed and no match
    overlaps them.
    """

    rules: Sequence[str] | None = None
    exclude_rules: Sequence[str] | None = None
    categories: Sequence[str] | None = None
    exclude_categories: Sequence[str] | None = None
    include_disabled: bool = False
    include_picky: bool = False
    keep_overlapping_matches: bool = False
    include_filtered: bool = False
    include_spelling: bool = True
    max_suggestions: int = 0
    max_text_bytes: int = 0
    only_rule_full_id: str | None = None
    spans: Sequence[Span] | None = None


@dataclass(frozen=True)
class Match:
    """One rule match returned by liblanguage.

    ``start``/``end`` are UTF-8 byte offsets into the checked text (matching
    the C API); ``line``/``column`` are 1-based and ``column`` is in Unicode
    code points. ``text`` is the matched substring decoded from the input.
    """

    rule_id: str
    rule_name: str
    category_id: str
    type: str
    message: str
    short_message: str
    start: int
    end: int
    line: int
    column: int
    suggestions: tuple[str, ...]
    text: str
    category_name: str = ""
    rule_url: str | None = None
    is_spelling: bool = False


@dataclass(frozen=True)
class LanguageInfo:
    code: str
    name: str
    locale: str
    data_dir: str | None
    features: int
    rule_count: int
    category_count: int


@dataclass(frozen=True)
class RuleInfo:
    id: str
    full_id: str
    name: str
    category_id: str
    category_name: str
    type: str
    url: str | None
    filter_class: str | None
    unsupported: str | None
    default_off: bool
    is_spelling: bool
    is_regexp: bool
    has_filter: bool
    example_count: int
    picky: bool = False
    priority: int = 0


@dataclass(frozen=True)
class CategoryInfo:
    id: str
    name: str
    type: str
    default_off: bool
    rule_count: int


@dataclass(frozen=True)
class TokenReading:
    token: str
    lemma: str | None
    pos: str | None


@dataclass(frozen=True)
class AnalysisToken:
    text: str
    start: int
    end: int
    line: int
    column: int
    sentence_index: int
    sentence_start: bool
    sentence_end: bool
    readings: tuple[TokenReading, ...]


@dataclass(frozen=True)
class AnalysisSentence:
    start: int
    end: int
    token_start: int
    token_count: int


@dataclass(frozen=True)
class Analysis:
    sentences: tuple[AnalysisSentence, ...]
    tokens: tuple[AnalysisToken, ...]


@dataclass(frozen=True)
class Diagnostic:
    severity: int
    code: str
    message: str
    rule_id: str | None


def _decode(value: bytes | None) -> str:
    if not value:
        return ""
    return value.decode("utf-8", errors="replace")


def _decode_opt(value: bytes | None) -> str | None:
    if not value:
        return None
    return value.decode("utf-8", errors="replace")


def _normalize_lang_code(code: str) -> str:
    """Normalize locale separators/case like the C API (es_ar -> es-AR)."""
    out: list[str] = []
    for i, part in enumerate(code.replace("_", "-").split("-")):
        if i == 0:
            out.append(part.lower())
        elif len(part) == 4 and part.isalpha():
            out.append(part[:1].upper() + part[1:].lower())
        elif (len(part) == 2 and part.isalpha()) or (len(part) == 3 and part.isdigit()):
            out.append(part.upper())
        else:
            out.append(part.lower())
    return "-".join(out)


def _encode_cstr(value: str, name: str) -> bytes:
    if not isinstance(value, str):
        raise TypeError(f"{name} must be str, got {type(value).__name__}")
    if "\x00" in value:
        raise ValueError(f"{name} must not contain NUL characters")
    return value.encode("utf-8")


def _library_candidates() -> list[str]:
    candidates: list[str] = []
    env_path = os.environ.get("LIBLANGUAGE_LIBRARY")
    if env_path:
        candidates.append(env_path)

    if sys.platform == "win32":
        names = ("language.dll", "liblanguage.dll")
    elif sys.platform == "darwin":
        names = ("liblanguage.dylib",)
    else:
        names = ("liblanguage.so",)

    # bindings/python/liblanguage.py -> repository root
    root = Path(__file__).resolve().parents[2]
    for name in names:
        candidates.append(str(root / "build" / name))
        candidates.append(str(root / name))

    found = ctypes.util.find_library("language")
    if found:
        candidates.append(found)
    return candidates


def _load_library(library_path: str | os.PathLike[str] | None = None) -> ctypes.CDLL:
    if library_path is not None:
        path = os.fspath(library_path)
        try:
            lib = ctypes.CDLL(path)
        except OSError as exc:
            raise LanguageError(f"cannot load liblanguage library {path!r}: {exc}") from exc
    else:
        errors: list[str] = []
        lib = None
        for candidate in _library_candidates():
            try:
                lib = ctypes.CDLL(candidate)
                break
            except OSError as exc:
                errors.append(f"{candidate}: {exc}")
        if lib is None:
            tried = "\n  ".join(errors) if errors else "(no candidates)"
            raise LanguageError(
                "cannot find the liblanguage shared library; build it with CMake "
                "(shared library enabled) or set LIBLANGUAGE_LIBRARY.\nTried:\n  " + tried
            )

    lib.ll_engine_new.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
    lib.ll_engine_new.restype = ctypes.c_int
    lib.ll_engine_free.argtypes = [ctypes.c_void_p]
    lib.ll_engine_free.restype = None
    lib.ll_engine_load_language.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.ll_engine_load_language.restype = ctypes.c_int
    lib.ll_engine_load_speller.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.ll_engine_load_speller.restype = ctypes.c_int
    check_args = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.POINTER(_LlCheckOptions),
        ctypes.POINTER(ctypes.c_void_p),
    ]
    lib.ll_check.argtypes = check_args
    lib.ll_check.restype = ctypes.c_int
    lib.ll_language_is_installed.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    lib.ll_language_is_installed.restype = ctypes.c_int
    lib.ll_language_has_speller.argtypes = [ctypes.c_char_p]
    lib.ll_language_has_speller.restype = ctypes.c_int
    lib.ll_check_sentence.argtypes = check_args
    lib.ll_check_sentence.restype = ctypes.c_int
    lib.ll_check_options_init.argtypes = [ctypes.POINTER(_LlCheckOptions)]
    lib.ll_check_options_init.restype = None
    lib.ll_result_free.argtypes = [ctypes.c_void_p]
    lib.ll_result_free.restype = None
    lib.ll_result_count.argtypes = [ctypes.c_void_p]
    lib.ll_result_count.restype = ctypes.c_size_t
    lib.ll_result_get.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    lib.ll_result_get.restype = ctypes.POINTER(_LlMatch)
    lib.ll_last_error.argtypes = []
    lib.ll_last_error.restype = ctypes.c_char_p
    lib.ll_version.argtypes = []
    lib.ll_version.restype = ctypes.c_char_p
    lib.ll_abi_version.argtypes = []
    lib.ll_abi_version.restype = ctypes.c_uint32

    lib.ll_supported_language_count.argtypes = []
    lib.ll_supported_language_count.restype = ctypes.c_size_t
    lib.ll_supported_language_info.argtypes = [ctypes.c_size_t, ctypes.POINTER(_LlLanguageInfo)]
    lib.ll_supported_language_info.restype = ctypes.c_int
    lib.ll_engine_language_count.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_engine_language_count.restype = ctypes.c_int
    lib.ll_engine_language_info.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_LlLanguageInfo)]
    lib.ll_engine_language_info.restype = ctypes.c_int
    lib.ll_engine_add_data_path.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.ll_engine_add_data_path.restype = ctypes.c_int
    lib.ll_engine_available_count.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_engine_available_count.restype = ctypes.c_int
    lib.ll_engine_available_info.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_LlLanguageInfo)]
    lib.ll_engine_available_info.restype = ctypes.c_int
    lib.ll_engine_find_available.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(_LlLanguageInfo)]
    lib.ll_engine_find_available.restype = ctypes.c_int
    lib.ll_engine_rule_count.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_engine_rule_count.restype = ctypes.c_int
    lib.ll_engine_rule_info.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(_LlRuleInfo)
    ]
    lib.ll_engine_rule_info.restype = ctypes.c_int
    lib.ll_engine_find_rule.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(_LlRuleInfo)
    ]
    lib.ll_engine_find_rule.restype = ctypes.c_int
    lib.ll_engine_category_count.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_engine_category_count.restype = ctypes.c_int
    lib.ll_engine_category_info.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(_LlCategoryInfo)
    ]
    lib.ll_engine_category_info.restype = ctypes.c_int

    lib.ll_engine_get_speller.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)
    ]
    lib.ll_engine_get_speller.restype = ctypes.c_int
    lib.ll_speller_check.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_int)]
    lib.ll_speller_check.restype = ctypes.c_int
    lib.ll_speller_suggest.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.POINTER(ctypes.POINTER(ctypes.c_char_p)),
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.ll_speller_suggest.restype = ctypes.c_int
    lib.ll_suggestions_free.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.c_size_t]
    lib.ll_suggestions_free.restype = None
    lib.ll_speller_set_user_dictionary.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.ll_speller_set_user_dictionary.restype = ctypes.c_int
    lib.ll_speller_user_word_count.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_speller_user_word_count.restype = ctypes.c_int
    lib.ll_speller_user_word_get.argtypes = [
        ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_char_p)
    ]
    lib.ll_speller_user_word_get.restype = ctypes.c_int
    for name in (
        "ll_speller_add_word",
        "ll_speller_remove_word",
        "ll_speller_add_ignore_word",
        "ll_speller_remove_ignore_word",
        "ll_speller_add_prohibit_word",
        "ll_speller_remove_prohibit_word",
    ):
        fn = getattr(lib, name)
        fn.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        fn.restype = ctypes.c_int

    lib.ll_engine_load_rules_file.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.ll_engine_load_rules_file.restype = ctypes.c_int
    lib.ll_engine_unload_language.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.ll_engine_unload_language.restype = ctypes.c_int
    lib.ll_engine_diagnostic_count.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_size_t)
    ]
    lib.ll_engine_diagnostic_count.restype = ctypes.c_int
    lib.ll_engine_diagnostic_get.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(_LlDiagnostic)
    ]
    lib.ll_engine_diagnostic_get.restype = ctypes.c_int
    lib.ll_analyze.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)
    ]
    lib.ll_analyze.restype = ctypes.c_int
    lib.ll_analysis_free.argtypes = [ctypes.c_void_p]
    lib.ll_analysis_free.restype = None
    lib.ll_analysis_sentence_count.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_analysis_sentence_count.restype = ctypes.c_int
    lib.ll_analysis_sentence_get.argtypes = [
        ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_LlAnalysisSentence)
    ]
    lib.ll_analysis_sentence_get.restype = ctypes.c_int
    lib.ll_analysis_token_count.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
    lib.ll_analysis_token_count.restype = ctypes.c_int
    lib.ll_analysis_token_get.argtypes = [
        ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_LlAnalysisToken)
    ]
    lib.ll_analysis_token_get.restype = ctypes.c_int
    return lib


def version(library_path: str | os.PathLike[str] | None = None) -> str:
    """Return the liblanguage library version string."""
    lib = _load_library(library_path)
    return _decode(lib.ll_version())


def _last_error(lib: ctypes.CDLL) -> str:
    return _decode(lib.ll_last_error()) or "unknown error"


def _language_info_from_struct(s: _LlLanguageInfo) -> LanguageInfo:
    return LanguageInfo(
        code=_decode(s.code),
        name=_decode(s.name),
        locale=_decode(s.locale),
        data_dir=_decode_opt(s.data_dir),
        features=int(s.features),
        rule_count=int(s.rule_count),
        category_count=int(s.category_count),
    )


def _rule_info_from_struct(s: _LlRuleInfo) -> RuleInfo:
    return RuleInfo(
        id=_decode(s.id),
        full_id=_decode(s.full_id),
        name=_decode(s.name),
        category_id=_decode(s.category_id),
        category_name=_decode(s.category_name),
        type=_decode(s.type),
        url=_decode_opt(s.url),
        filter_class=_decode_opt(s.filter_class),
        unsupported=_decode_opt(s.unsupported),
        default_off=bool(s.default_off),
        is_spelling=bool(s.is_spelling),
        is_regexp=bool(s.is_regexp),
        has_filter=bool(s.has_filter),
        example_count=int(s.example_count),
        picky=bool(s.picky),
        priority=int(s.priority),
    )


def _category_info_from_struct(s: _LlCategoryInfo) -> CategoryInfo:
    return CategoryInfo(
        id=_decode(s.id),
        name=_decode(s.name),
        type=_decode(s.type),
        default_off=bool(s.default_off),
        rule_count=int(s.rule_count),
    )


def supported_languages(library_path: str | os.PathLike[str] | None = None) -> list[LanguageInfo]:
    """List the language codes and metadata compiled into the library."""
    lib = _load_library(library_path)
    count = int(lib.ll_supported_language_count())
    result: list[LanguageInfo] = []
    for i in range(count):
        info = _LlLanguageInfo()
        info.struct_size = ctypes.sizeof(_LlLanguageInfo)
        info.abi_version = _ABI_VERSION
        rc = lib.ll_supported_language_info(i, ctypes.byref(info))
        if rc != 0:
            raise LanguageError(_last_error(lib), rc)
        result.append(_language_info_from_struct(info))
    return result


def _new_check_options_struct() -> _LlCheckOptions:
    opts = _LlCheckOptions()
    opts.struct_size = ctypes.sizeof(_LlCheckOptions)
    opts.abi_version = _ABI_VERSION
    opts.include_spelling = 1
    return opts


def _make_string_list(values: Sequence[str] | None, name: str):
    items = tuple(values or ())
    if not items:
        return None, None, None
    storage = [_encode_cstr(v, name) for v in items]
    array = (ctypes.c_char_p * len(storage))(*storage)
    return storage, array, ctypes.cast(array, ctypes.POINTER(ctypes.c_char_p))


class Speller:
    """Borrowed speller handle for one loaded language.

    Obtained from :meth:`Engine.speller`. Read-only calls are safe to use
    concurrently; word/ignore/prohibit mutations should not race with checks.
    """

    def __init__(self, lib: ctypes.CDLL, handle: int, engine: "Engine", lang_code: str) -> None:
        self._lib = lib
        self._handle = ctypes.c_void_p(handle)
        self._engine = engine
        self.lang_code = lang_code

    def _require_open(self) -> ctypes.c_void_p:
        self._engine._require_open()
        if not self._handle or not self._handle.value:
            raise LanguageError("speller is closed")
        return self._handle

    def check(self, word: str) -> bool:
        """Return True if ``word`` is misspelled according to the language speller."""
        handle = self._require_open()
        w = _encode_cstr(word, "word")
        misspelled = ctypes.c_int(0)
        rc = self._lib.ll_speller_check(handle, w, ctypes.byref(misspelled))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        return bool(misspelled.value)

    def suggest(self, word: str, max_suggestions: int = 0) -> tuple[str, ...]:
        """Return spelling suggestions for ``word``."""
        handle = self._require_open()
        if max_suggestions < 0:
            raise ValueError("max_suggestions must be >= 0")
        w = _encode_cstr(word, "word")
        out = ctypes.POINTER(ctypes.c_char_p)()
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_speller_suggest(handle, w, max_suggestions, ctypes.byref(out), ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        try:
            return tuple(_decode(out[i]) for i in range(int(count.value)))
        finally:
            self._lib.ll_suggestions_free(out, count)

    def _mutate(self, fn_name: str, word: str) -> None:
        handle = self._require_open()
        w = _encode_cstr(word, "word")
        fn = getattr(self._lib, fn_name)
        rc = fn(handle, w)
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)

    def add_word(self, word: str) -> None:
        self._mutate("ll_speller_add_word", word)

    def remove_word(self, word: str) -> None:
        self._mutate("ll_speller_remove_word", word)

    def set_user_dictionary(self, path: str | os.PathLike[str] | None) -> None:
        """Load ``path`` and update it on every add/remove word.

        A missing file is fine (it is created by the first added word).
        Passing ``None`` or an empty string disables saving; words already in
        memory stay. Lines starting with ``#`` and blank lines are ignored.
        """
        handle = self._require_open()
        p = None if path is None else _encode_cstr(os.fspath(path), "path")
        rc = self._lib.ll_speller_set_user_dictionary(handle, p)
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)

    def user_words(self) -> tuple[str, ...]:
        """Return the words of the user dictionary, sorted."""
        handle = self._require_open()
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_speller_user_word_count(handle, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[str] = []
        for i in range(int(count.value)):
            word = ctypes.c_char_p()
            rc = self._lib.ll_speller_user_word_get(handle, i, ctypes.byref(word))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            result.append(_decode(word.value))
        return tuple(result)

    def add_ignore_word(self, word: str) -> None:
        self._mutate("ll_speller_add_ignore_word", word)

    def remove_ignore_word(self, word: str) -> None:
        self._mutate("ll_speller_remove_ignore_word", word)

    def add_prohibit_word(self, word: str) -> None:
        self._mutate("ll_speller_add_prohibit_word", word)

    def remove_prohibit_word(self, word: str) -> None:
        self._mutate("ll_speller_remove_prohibit_word", word)


class Engine:
    """A liblanguage engine holding zero or more loaded languages.

    Loaded language data is immutable and can be shared across threads; each
    ``check`` call allocates its own result. Use as a context manager or call
    :meth:`close` explicitly.
    """

    def __init__(
        self,
        library_path: str | os.PathLike[str] | None = None,
        data_root: str | os.PathLike[str] | None = None,
        user_dictionary_dir: str | os.PathLike[str] | None = None,
    ) -> None:
        self._lib = _load_library(library_path)
        self._engine = ctypes.c_void_p()
        rc = self._lib.ll_engine_new(ctypes.byref(self._engine))
        if rc != 0 or not self._engine.value:
            raise LanguageError(_last_error(self._lib), rc)
        if data_root is None:
            data_root = os.environ.get("LIBLANGUAGE_DATA_ROOT")
        self._data_root = os.fspath(data_root) if data_root is not None else None
        self._data_paths: list[str] = []
        if self._data_root:
            self.add_data_path(self._data_root)
        if user_dictionary_dir is None:
            user_dictionary_dir = os.environ.get("LIBLANGUAGE_USER_DICTIONARY_DIR")
        self._user_dictionary_dir = (
            os.fspath(user_dictionary_dir) if user_dictionary_dir is not None else None
        )
        self.library_path = os.fspath(library_path) if library_path is not None else None

    def __enter__(self) -> "Engine":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def close(self) -> None:
        """Free the underlying C engine. Safe to call more than once."""
        if self._engine is not None and self._engine.value:
            self._lib.ll_engine_free(self._engine)
            self._engine = ctypes.c_void_p()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    def _require_open(self) -> ctypes.c_void_p:
        if not self._engine or not self._engine.value:
            raise LanguageError("engine is closed")
        return self._engine

    def _data_path(self, lang_code: str, data_dir: str | os.PathLike[str] | None) -> bytes | None:
        """Return the data path to give to the C library (None: it looks for it)."""
        if data_dir is not None:
            return _encode_cstr(os.fspath(data_dir), "data_dir")
        if self._data_root is None or self.find_available(lang_code) is not None:
            return None
        code = _normalize_lang_code(lang_code).split("-", 1)[0]
        return _encode_cstr(os.path.join(self._data_root, code), "data_dir")

    def is_installed(self, lang_code: str, data_dir: str | os.PathLike[str] | None = None) -> bool:
        """Return whether there is data or a system dictionary for ``lang_code``, without loading it.

        ``data_dir`` and ``data_root`` work as in :meth:`load_language`;
        :meth:`find_available` tells also what the language can do.
        Non-compiled-in codes return True when a matching system Hunspell
        dictionary is installed.
        """
        self._require_open()
        if data_dir is None:
            return self.find_available(lang_code) is not None
        code = _encode_cstr(lang_code, "lang_code")
        return bool(self._lib.ll_language_is_installed(code, self._data_path(lang_code, data_dir)))

    def has_speller(self, lang_code: str) -> bool:
        """Return whether :meth:`speller` works for ``lang_code``, without loading it.

        German, Galician, Danish and spelling-only system dictionary languages
        need ``libhunspell`` in the system.
        """
        self._require_open()
        return bool(self._lib.ll_language_has_speller(_encode_cstr(lang_code, "lang_code")))

    def load_language(self, lang_code: str, data_dir: str | os.PathLike[str] | None = None) -> "Engine":
        """Load a language pack (``"es"``, ``"gl"``, ``"it"``, ``"da"``, ``"sk"``,
        ``"ro"``, ``"fr"``, ``"ast"``, ``"br"``, ``"pt"``, ``"de"``, ``"ca"``, ``"en"`` or a regional
        variant such as ``"en-GB"``/``"pt-BR"``) and return ``self``.

        If ``data_dir`` is omitted, ``<data_root>/<lang_code>`` is used when
        ``data_root`` was provided (argument or ``LIBLANGUAGE_DATA_ROOT``); for
        region variants such as ``en-GB`` whose directory does not exist, the
        base language directory (``<data_root>/en``) is used. Otherwise the C
        library's compiled-in data path is used.

        For a code without a compiled-in loader (for example ``"nl-NL"``), a
        matching system Hunspell dictionary is loaded as a spelling-only
        language, and also for one of ours whose data is not installed; use
        :meth:`available` to list them. Regional locales of a
        compiled-in language (for example ``"es-AR"`` or ``"es_ES"``) load
        the base pack; ``es-AR`` accepts also the words of the ``es_AR`` system
        dictionary when available, and ``es-ES`` does not look for one. Codes are normalized (``es_ar`` -> ``es-AR``).
        """
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        rc = self._lib.ll_engine_load_language(engine, code, self._data_path(lang_code, data_dir))
        if rc != 0:
            raise LanguageError(
                f"failed to load language {lang_code!r}: {_last_error(self._lib)}", rc
            )
        return self

    def load_speller(self, lang_code: str, data_dir: str | os.PathLike[str] | None = None) -> "Engine":
        """Load only what :meth:`speller` needs, in much less memory, and return ``self``.

        A later :meth:`load_language` with the same code adds the rules; the
        :class:`Speller` and its words stay. Until then :meth:`check` fails.
        """
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        rc = self._lib.ll_engine_load_speller(engine, code, self._data_path(lang_code, data_dir))
        if rc != 0:
            raise LanguageError(
                f"failed to load the speller of {lang_code!r}: {_last_error(self._lib)}", rc
            )
        return self

    def languages(self) -> list[LanguageInfo]:
        """List the languages loaded in this engine."""
        engine = self._require_open()
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_engine_language_count(engine, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[LanguageInfo] = []
        for i in range(int(count.value)):
            info = _LlLanguageInfo()
            info.struct_size = ctypes.sizeof(_LlLanguageInfo)
            info.abi_version = _ABI_VERSION
            rc = self._lib.ll_engine_language_info(engine, i, ctypes.byref(info))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            result.append(_language_info_from_struct(info))
        return result

    def rules(self, lang_code: str) -> list[RuleInfo]:
        """List all rules (including the synthetic spelling rule) for a language."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_engine_rule_count(engine, code, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[RuleInfo] = []
        for i in range(int(count.value)):
            info = _LlRuleInfo()
            info.struct_size = ctypes.sizeof(_LlRuleInfo)
            info.abi_version = _ABI_VERSION
            rc = self._lib.ll_engine_rule_info(engine, code, i, ctypes.byref(info))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            result.append(_rule_info_from_struct(info))
        return result

    def rule(self, lang_code: str, rule_id: str) -> RuleInfo | None:
        """Find a rule by base or full id, or return None if not found."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        rid = _encode_cstr(rule_id, "rule_id")
        info = _LlRuleInfo()
        info.struct_size = ctypes.sizeof(_LlRuleInfo)
        info.abi_version = _ABI_VERSION
        rc = self._lib.ll_engine_find_rule(engine, code, rid, ctypes.byref(info))
        if rc == -11:  # LL_ERROR_NOT_FOUND
            return None
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        return _rule_info_from_struct(info)

    def categories(self, lang_code: str) -> list[CategoryInfo]:
        """List categories for a loaded language."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_engine_category_count(engine, code, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[CategoryInfo] = []
        for i in range(int(count.value)):
            info = _LlCategoryInfo()
            info.struct_size = ctypes.sizeof(_LlCategoryInfo)
            info.abi_version = _ABI_VERSION
            rc = self._lib.ll_engine_category_info(engine, code, i, ctypes.byref(info))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            result.append(_category_info_from_struct(info))
        return result

    def available(self) -> list[LanguageInfo]:
        """List the languages that :meth:`load_language` can load here.

        They are those with data, their regions with a system dictionary
        (``es-AR``) and the system dictionaries of other languages. An entry
        without ``FEATURE_GRAMMAR`` in ``features`` only has spelling.
        """
        engine = self._require_open()
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_engine_available_count(engine, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[LanguageInfo] = []
        for i in range(int(count.value)):
            info = _LlLanguageInfo()
            info.struct_size = ctypes.sizeof(_LlLanguageInfo)
            info.abi_version = _ABI_VERSION
            rc = self._lib.ll_engine_available_info(engine, i, ctypes.byref(info))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            language = _language_info_from_struct(info)
            if self._can_use(language):
                result.append(language)
        return result

    def find_available(self, lang_code: str) -> LanguageInfo | None:
        """Tell about one code, also if :meth:`available` does not list it
        (``es-MX`` uses the data of ``es``), or return None if it cannot be loaded."""
        engine = self._require_open()
        info = _LlLanguageInfo()
        info.struct_size = ctypes.sizeof(_LlLanguageInfo)
        info.abi_version = _ABI_VERSION
        code = _encode_cstr(lang_code, "lang_code")
        if self._lib.ll_engine_find_available(engine, code, ctypes.byref(info)) != 0:
            return None
        language = _language_info_from_struct(info)
        return language if self._can_use(language) else None

    def _can_use(self, info: LanguageInfo) -> bool:
        """With ``data_root``, the compiled-in data directories are not used."""
        if self._data_root is None or not info.features & FEATURE_GRAMMAR:
            return True
        return any(
            os.path.dirname(info.data_dir or "") == path.rstrip(os.sep) for path in self._data_paths
        )

    def add_data_path(self, path: str | os.PathLike[str]) -> "Engine":
        """Add a directory with ``CODE.llpack`` files or ``CODE`` directories.

        They are searched in order when no ``data_dir`` is given; ``data_root``
        is the first one.
        """
        engine = self._require_open()
        text = os.fspath(path)
        rc = self._lib.ll_engine_add_data_path(engine, _encode_cstr(text, "path"))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        self._data_paths.append(text)
        return self

    def speller(
        self,
        lang_code: str,
        user_dictionary: str | os.PathLike[str] | None = None,
    ) -> Speller:
        """Return a borrowed :class:`Speller` handle for a loaded language.

        ``user_dictionary`` loads (and future add/remove operations update)
        a user dictionary file for the language. When omitted and the engine
        has ``user_dictionary_dir`` (or ``LIBLANGUAGE_USER_DICTIONARY_DIR``),
        ``<dir>/<lang_code>.dic`` is used.
        """
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        handle = ctypes.c_void_p()
        rc = self._lib.ll_engine_get_speller(engine, code, ctypes.byref(handle))
        if rc != 0 or not handle.value:
            raise LanguageError(_last_error(self._lib), rc)
        speller = Speller(self._lib, handle.value, self, lang_code)
        if user_dictionary is None and self._user_dictionary_dir is not None:
            user_dictionary = os.path.join(
                self._user_dictionary_dir, f"{_normalize_lang_code(lang_code)}.dic"
            )
        if user_dictionary is not None:
            speller.set_user_dictionary(user_dictionary)
        return speller

    def load_rules_file(self, lang_code: str, xml_path: str | os.PathLike[str]) -> "Engine":
        """Append user rules/categories from an extra grammar XML file."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        path = _encode_cstr(os.fspath(xml_path), "xml_path")
        rc = self._lib.ll_engine_load_rules_file(engine, code, path)
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        return self

    def unload_language(self, lang_code: str) -> None:
        """Unload all loaded instances of ``lang_code`` from this engine."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        rc = self._lib.ll_engine_unload_language(engine, code)
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)

    def diagnostics(self, lang_code: str) -> list[Diagnostic]:
        """Return structured load diagnostics for a loaded language."""
        engine = self._require_open()
        code = _encode_cstr(lang_code, "lang_code")
        count = ctypes.c_size_t(0)
        rc = self._lib.ll_engine_diagnostic_count(engine, code, ctypes.byref(count))
        if rc != 0:
            raise LanguageError(_last_error(self._lib), rc)
        result: list[Diagnostic] = []
        for i in range(int(count.value)):
            d = _LlDiagnostic()
            d.struct_size = ctypes.sizeof(_LlDiagnostic)
            d.abi_version = _ABI_VERSION
            rc = self._lib.ll_engine_diagnostic_get(engine, code, i, ctypes.byref(d))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            result.append(
                Diagnostic(
                    severity=int(d.severity),
                    code=_decode(d.code),
                    message=_decode(d.message),
                    rule_id=_decode_opt(d.rule_id),
                )
            )
        return result

    def analyze(self, text: str, lang_code: str) -> Analysis:
        """Tokenize, segment, tag and disambiguate ``text``."""
        engine = self._require_open()
        if not isinstance(text, str):
            raise TypeError(f"text must be str, got {type(text).__name__}")
        if "\x00" in text:
            raise ValueError("text must not contain NUL characters")
        code = _encode_cstr(lang_code, "lang_code")
        data = text.encode("utf-8")
        handle = ctypes.c_void_p()
        rc = self._lib.ll_analyze(engine, code, data, ctypes.byref(handle))
        if rc != 0 or not handle.value:
            raise LanguageError(_last_error(self._lib), rc)
        try:
            ns = ctypes.c_size_t(0)
            nt = ctypes.c_size_t(0)
            rc = self._lib.ll_analysis_sentence_count(handle, ctypes.byref(ns))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            rc = self._lib.ll_analysis_token_count(handle, ctypes.byref(nt))
            if rc != 0:
                raise LanguageError(_last_error(self._lib), rc)
            sentences: list[AnalysisSentence] = []
            for i in range(int(ns.value)):
                s = _LlAnalysisSentence()
                s.struct_size = ctypes.sizeof(_LlAnalysisSentence)
                s.abi_version = _ABI_VERSION
                rc = self._lib.ll_analysis_sentence_get(handle, i, ctypes.byref(s))
                if rc != 0:
                    raise LanguageError(_last_error(self._lib), rc)
                sentences.append(
                    AnalysisSentence(
                        start=int(s.start),
                        end=int(s.end),
                        token_start=int(s.token_start),
                        token_count=int(s.token_count),
                    )
                )
            tokens: list[AnalysisToken] = []
            for i in range(int(nt.value)):
                t = _LlAnalysisToken()
                t.struct_size = ctypes.sizeof(_LlAnalysisToken)
                t.abi_version = _ABI_VERSION
                rc = self._lib.ll_analysis_token_get(handle, i, ctypes.byref(t))
                if rc != 0:
                    raise LanguageError(_last_error(self._lib), rc)
                readings = tuple(
                    TokenReading(
                        token=_decode(t.readings[j].token),
                        lemma=_decode_opt(t.readings[j].lemma),
                        pos=_decode_opt(t.readings[j].pos),
                    )
                    for j in range(int(t.reading_count))
                    if t.readings
                )
                tokens.append(
                    AnalysisToken(
                        text=_decode(t.text),
                        start=int(t.start),
                        end=int(t.end),
                        line=int(t.line),
                        column=int(t.column),
                        sentence_index=int(t.sentence_index),
                        sentence_start=bool(t.sentence_start),
                        sentence_end=bool(t.sentence_end),
                        readings=readings,
                    )
                )
            return Analysis(sentences=tuple(sentences), tokens=tuple(tokens))
        finally:
            self._lib.ll_analysis_free(handle)

    def _check(
        self,
        text: str,
        lang_code: str,
        options: CheckOptions | None,
        single_sentence: bool,
    ) -> list[Match]:
        engine = self._require_open()
        if not isinstance(text, str):
            raise TypeError(f"text must be str, got {type(text).__name__}")
        if "\x00" in text:
            raise ValueError("text must not contain NUL characters")
        code = _encode_cstr(lang_code, "lang_code")
        data = text.encode("utf-8")

        keepalive = []
        opts_struct = None
        opts_ptr = None
        if options is not None:
            if not isinstance(options, CheckOptions):
                raise TypeError("options must be CheckOptions or None")
            if options.max_suggestions < 0:
                raise ValueError("max_suggestions must be >= 0")
            if options.max_text_bytes < 0:
                raise ValueError("max_text_bytes must be >= 0")
            opts_struct = _new_check_options_struct()
            for field, values, label in (
                ("rules", options.rules, "rule id"),
                ("exclude_rules", options.exclude_rules, "excluded rule id"),
                ("categories", options.categories, "category"),
                ("exclude_categories", options.exclude_categories, "excluded category"),
            ):
                storage, array, ptr = _make_string_list(values, label)
                if storage is not None:
                    keepalive.extend([storage, array])
                    setattr(opts_struct, field, ptr)
                    setattr(opts_struct, field.replace("rules", "rule_count").replace("categories", "category_count"), len(storage))
                else:
                    setattr(opts_struct, field, None)
                    setattr(opts_struct, field.replace("rules", "rule_count").replace("categories", "category_count"), 0)
            opts_struct.include_disabled = 1 if options.include_disabled else 0
            opts_struct.include_picky = 1 if options.include_picky else 0
            opts_struct.keep_overlapping_matches = 1 if options.keep_overlapping_matches else 0
            opts_struct.include_filtered = 1 if options.include_filtered else 0
            opts_struct.include_spelling = 1 if options.include_spelling else 0
            opts_struct.max_suggestions = int(options.max_suggestions)
            opts_struct.max_text_bytes = int(options.max_text_bytes)
            if options.only_rule_full_id:
                only_full_id = _encode_cstr(options.only_rule_full_id, "only_rule_full_id")
                keepalive.append(only_full_id)
                opts_struct.only_rule_full_id = only_full_id
            else:
                opts_struct.only_rule_full_id = None
            if options.spans:
                if not hasattr(self._lib, "ll_check_options_init_sized"):
                    raise LanguageError("this version of liblanguage does not support spans")
                for s in options.spans:
                    if s.start < 0 or s.end < 0 or s.role < 0:
                        raise ValueError(f"invalid span: {s}")
                spans = (_LlSpan * len(options.spans))(
                    *(_LlSpan(s.start, s.end, s.role, 0) for s in options.spans))
                keepalive.append(spans)
                opts_struct.spans = spans
                opts_struct.span_count = len(spans)
                opts_struct.span_size = ctypes.sizeof(_LlSpan)
            opts_ptr = ctypes.byref(opts_struct)

        result = ctypes.c_void_p()
        fn = self._lib.ll_check_sentence if single_sentence else self._lib.ll_check
        rc = fn(engine, code, data, opts_ptr, ctypes.byref(result))
        if rc != 0 or not result.value:
            raise LanguageError(_last_error(self._lib), rc)

        try:
            count = self._lib.ll_result_count(result)
            matches: list[Match] = []
            for i in range(count):
                ptr = self._lib.ll_result_get(result, i)
                if not ptr:
                    continue
                m = ptr.contents
                start = int(m.from_pos)
                end = int(m.to_pos)
                suggestions = tuple(
                    _decode(m.suggestions[j])
                    for j in range(int(m.suggestion_count))
                    if m.suggestions
                )
                matches.append(
                    Match(
                        rule_id=_decode(m.rule_id),
                        rule_name=_decode(m.rule_name),
                        category_id=_decode(m.category_id),
                        type=_decode(m.type),
                        message=_decode(m.message),
                        short_message=_decode(m.short_message),
                        start=start,
                        end=end,
                        line=int(m.line),
                        column=int(m.column),
                        suggestions=suggestions,
                        text=data[start:end].decode("utf-8", errors="replace"),
                        category_name=_decode(m.category_name),
                        rule_url=_decode_opt(m.rule_url),
                        is_spelling=bool(m.is_spelling),
                    )
                )
            return matches
        finally:
            self._lib.ll_result_free(result)

    def check(
        self,
        text: str,
        lang_code: str,
        options: CheckOptions | None = None,
    ) -> list[Match]:
        """Check ``text`` with ``lang_code`` and return matches in order."""
        return self._check(text, lang_code, options, False)

    def check_sentence(
        self,
        text: str,
        lang_code: str,
        options: CheckOptions | None = None,
    ) -> list[Match]:
        """Check ``text`` as a single sentence (no sentence splitting)."""
        return self._check(text, lang_code, options, True)
