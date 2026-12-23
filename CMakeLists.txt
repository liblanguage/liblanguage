cmake_minimum_required(VERSION 3.16)
project(liblanguage VERSION 0.6.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(LL_BUILD_SHARED "Build shared library" ON)
option(LL_BUILD_TOOLS "Build CLI tools" ON)
option(LL_BUILD_TESTS "Build tests" ON)
option(LL_BUILD_FUZZERS "Build libFuzzer harnesses (requires Clang)" OFF)
option(LL_USE_XML "Build XML grammar/disambiguation loaders (requires libxml2)" ON)
option(LL_USE_HUNSPELL "Link libhunspell when available (spelling for gl/da/de and system dictionaries)" ON)
set(LL_DATA_DIR "" CACHE PATH "Default data directory compiled into the library (defaults to data/es in the source tree)")
set(LL_DATA_ROOT "" CACHE PATH "Root directory containing per-language data directories (defaults to the parent of LL_DATA_DIR, or data in the source tree)")

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
# The rules of several languages have lookbehinds of variable length, which older
# versions reject: those rules would be lost, and the language packs not load.
set(LL_PCRE2_MINIMUM 10.43)
pkg_check_modules(PCRE2 IMPORTED_TARGET libpcre2-8>=${LL_PCRE2_MINIMUM})
if(NOT PCRE2_FOUND)
    pkg_check_modules(PCRE2_ANY QUIET libpcre2-8)
    if(PCRE2_ANY_FOUND)
        set(LL_PCRE2_STATUS "version ${PCRE2_ANY_VERSION} was found")
    else()
        set(LL_PCRE2_STATUS "it was not found")
    endif()
    message(FATAL_ERROR "liblanguage needs PCRE2 (libpcre2-8) ${LL_PCRE2_MINIMUM} or newer, "
        "but ${LL_PCRE2_STATUS}. An older one cannot compile some rules of "
        "English, French, Portuguese, German and Galician. If your system has no newer package, build PCRE2 from "
        "https://github.com/PCRE2Project/pcre2/releases and set PKG_CONFIG_PATH to the "
        "lib/pkgconfig directory where you installed it.")
endif()
set(LL_XML_LINK "")
if(LL_USE_XML)
    pkg_check_modules(LIBXML2 REQUIRED IMPORTED_TARGET libxml-2.0)
    set(LL_XML_LINK PkgConfig::LIBXML2)
endif()
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    message(STATUS "liblanguage: zlib found; bundle compression enabled")
endif()
set(LL_PC_PRIVATE_LIBS "-lpcre2-8")
if(LL_USE_XML)
    string(APPEND LL_PC_PRIVATE_LIBS " -lxml2")
endif()
if(ZLIB_FOUND)
    string(APPEND LL_PC_PRIVATE_LIBS " -lz")
endif()
string(APPEND LL_PC_PRIVATE_LIBS " -lm")

set(LL_HUNSPELL_LINK "")
set(LL_HUNSPELL_INCLUDE "")
if(LL_USE_HUNSPELL)
    pkg_check_modules(HUNSPELL QUIET IMPORTED_TARGET hunspell)
    if(HUNSPELL_FOUND)
        set(LL_HUNSPELL_LINK PkgConfig::HUNSPELL)
        foreach(_hulib IN LISTS HUNSPELL_LIBRARIES)
            string(APPEND LL_PC_PRIVATE_LIBS " -l${_hulib}")
        endforeach()
    else()
        find_path(HUNSPELL_INCLUDE_DIR NAMES hunspell.h PATH_SUFFIXES hunspell)
        find_library(HUNSPELL_LIBRARY NAMES hunspell hunspell-1.7)
        if(HUNSPELL_INCLUDE_DIR AND HUNSPELL_LIBRARY)
            set(LL_HUNSPELL_LINK ${HUNSPELL_LIBRARY})
            set(LL_HUNSPELL_INCLUDE ${HUNSPELL_INCLUDE_DIR})
            string(APPEND LL_PC_PRIVATE_LIBS " ${HUNSPELL_LIBRARY}")
        endif()
    endif()
    if(LL_HUNSPELL_LINK)
        # Many dictionaries are not in UTF-8. It is part of the C library in
        # Linux and a library of its own in macOS and MinGW.
        find_package(Iconv REQUIRED)
        list(APPEND LL_HUNSPELL_LINK Iconv::Iconv)
        if(NOT Iconv_IS_BUILT_IN)
            string(APPEND LL_PC_PRIVATE_LIBS " -liconv")
        endif()
        message(STATUS "liblanguage: libhunspell found; Hunspell spelling enabled")
    else()
        message(STATUS "liblanguage: libhunspell not found; building without Hunspell spelling (use -DLL_USE_HUNSPELL=OFF to skip the search)")
    endif()
endif()

add_library(utf8proc STATIC
    third_party/utf8proc/utf8proc.c
)
target_include_directories(utf8proc PUBLIC third_party/utf8proc)
target_compile_definitions(utf8proc PUBLIC UTF8PROC_STATIC)
set_target_properties(utf8proc PROPERTIES C_VISIBILITY_PRESET hidden)

set(LL_SOURCES
    src/core/arena.c
    src/core/util.c
    src/core/utf8.c
    src/core/fsa.c
    src/core/dict.c
    src/core/regex.c
    src/core/minixml.c
    src/core/pack.c
    src/core/bundle.c
    src/core/rule_index.c
    src/core/rule_priority.c
    src/core/native_rules.c
    src/core/native_rules_extra.c
    src/core/native_replace.c
    src/core/native_compound.c
    src/core/native_misc.c
    src/core/native_repeated.c
    src/core/native_style.c
    src/core/native_units.c
    src/core/native_coherency.c
    src/core/pattern.c
    src/core/matcher.c
    src/core/unifier.c
    src/core/suggestions.c
    src/core/filters.c
    src/core/speller.c
    src/core/hunspell.c
    src/core/system_dict.c
    src/core/spelling.c
    src/core/multitoken.c
    src/core/filter_util.c
    src/core/multiword_chunker.c
    src/core/srx.c
    src/core/disambig.c
    src/core/engine.c
    src/core/tokenizer.c
    src/core/tagger.c
    src/core/sentence.c
    src/core/spans.c
    src/lang/es/spanish.c
    src/lang/es/spanish_tokenizer.c
    src/lang/es/spanish_tagger.c
    src/lang/es/spanish_filters.c
    src/lang/es/spanish_spelling.c
    src/lang/es/spanish_agreement.c
    src/lang/gl/galician.c
    src/lang/gl/galician_tokenizer.c
    src/lang/gl/galician_tagger.c
    src/lang/it/italian.c
    src/lang/it/italian_filters.c
    src/lang/da/danish.c
    src/lang/sk/slovak.c
    src/lang/ro/romanian.c
    src/lang/ast/asturian.c
    src/lang/br/breton.c
    src/lang/br/breton_tokenizer.c
    src/lang/br/breton_tagger.c
    src/lang/br/breton_filters.c
    src/lang/br/breton_native.c
    src/lang/ca/catalan.c
    src/lang/ca/catalan_tokenizer.c
    src/lang/ca/catalan_tagger.c
    src/lang/ca/catalan_synth.c
    src/lang/ca/catalan_adapt.c
    src/lang/ca/catalan_verbs.c
    src/lang/ca/catalan_filters.c
    src/lang/ca/catalan_phrase_filters.c
    src/lang/ca/catalan_spelling.c
    src/lang/ca/catalan_native.c
    src/lang/de/german.c
    src/lang/de/german_compound.c
    src/lang/de/german_tagger.c
    src/lang/de/german_spelling.c
    src/lang/de/german_filters.c
    src/lang/de/german_synth.c
    src/lang/de/german_chunker.c
    src/lang/de/german_agreement.c
    src/lang/de/german_case.c
    src/lang/de/german_comma.c
    src/lang/de/german_native.c
    src/lang/de/german_style.c
    src/lang/de/german_verb.c
    src/lang/pt/portuguese.c
    src/lang/pt/portuguese_tokenizer.c
    src/lang/pt/portuguese_tagger.c
    src/lang/pt/portuguese_synth.c
    src/lang/pt/portuguese_filters.c
    src/lang/pt/portuguese_spelling.c
    src/lang/pt/portuguese_native.c
    src/lang/en/english.c
    src/lang/en/english_tokenizer.c
    src/lang/en/english_chunker.c
    src/lang/en/english_synth.c
    src/lang/en/english_native.c
    src/lang/en/english_filters.c
    src/lang/en/english_spelling.c
    src/lang/fr/french.c
    src/lang/fr/french_native.c
    src/lang/fr/french_tokenizer.c
    src/lang/fr/french_tagger.c
    src/lang/fr/french_synth.c
    src/lang/fr/french_spelling.c
    src/lang/fr/french_filters.c
)
if(LL_USE_XML)
    list(APPEND LL_SOURCES src/core/xml.c src/core/grammar.c)
else()
    list(APPEND LL_SOURCES src/core/grammar_stub.c)
endif()

if(NOT LL_DATA_DIR)
    set(LL_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data/es")
endif()
if(NOT LL_DATA_ROOT)
    if(LL_DATA_DIR AND NOT LL_DATA_DIR STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/data/es")
        get_filename_component(LL_DATA_ROOT "${LL_DATA_DIR}" DIRECTORY)
    else()
        set(LL_DATA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/data")
    endif()
endif()

set(LL_LIB_TYPE STATIC)
if(LL_BUILD_SHARED)
    set(LL_LIB_TYPE SHARED)
endif()

add_library(language_objects OBJECT ${LL_SOURCES})
target_include_directories(language_objects
    PUBLIC include
    PRIVATE src
)
target_link_libraries(language_objects
    PUBLIC utf8proc
    PRIVATE PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} Threads::Threads ${CMAKE_DL_LIBS} m
)
if(LL_HUNSPELL_INCLUDE)
    target_include_directories(language_objects PRIVATE ${LL_HUNSPELL_INCLUDE})
endif()
if(LL_HUNSPELL_LINK)
    target_compile_definitions(language_objects PRIVATE LL_HAVE_HUNSPELL=1)
endif()
if(ZLIB_FOUND)
    target_compile_definitions(language_objects PRIVATE LL_HAVE_ZLIB)
    target_link_libraries(language_objects PRIVATE ZLIB::ZLIB)
endif()
target_compile_definitions(language_objects PRIVATE
    _GNU_SOURCE
    LL_DEFAULT_DATA_DIR="${LL_DATA_DIR}"
    LL_DEFAULT_DATA_ROOT="${LL_DATA_ROOT}"
)
if(LL_USE_XML)
    target_compile_definitions(language_objects PRIVATE LL_USE_XML=1)
endif()
if(LL_BUILD_SHARED)
    target_compile_definitions(language_objects PRIVATE LL_BUILDING_LIBRARY)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(language_objects PRIVATE -fvisibility=hidden)
    endif()
endif()
target_compile_options(language_objects PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_library(language ${LL_LIB_TYPE} $<TARGET_OBJECTS:language_objects>)
target_include_directories(language PUBLIC include)
target_link_libraries(language
    PUBLIC utf8proc
    PRIVATE PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} Threads::Threads ${CMAKE_DL_LIBS} m
)
if(ZLIB_FOUND)
    target_link_libraries(language PRIVATE ZLIB::ZLIB)
endif()
set_target_properties(language PROPERTIES
    OUTPUT_NAME language
    VERSION ${PROJECT_VERSION}
    SOVERSION 1
)

if(LL_BUILD_TOOLS)
    add_executable(ll-check tools/ll-check.c)
    target_link_libraries(ll-check PRIVATE language)
    add_executable(ll-conformance tools/ll-conformance.c)
    target_include_directories(ll-conformance PRIVATE src)
    target_link_libraries(ll-conformance PRIVATE language_objects utf8proc PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} ${CMAKE_DL_LIBS} m)
    if(ZLIB_FOUND)
        target_link_libraries(ll-conformance PRIVATE ZLIB::ZLIB)
    endif()
    add_executable(ll-data tools/ll-data.c)
    target_include_directories(ll-data PRIVATE src)
    target_link_libraries(ll-data PRIVATE language_objects utf8proc PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} ${CMAKE_DL_LIBS} m)
    if(ZLIB_FOUND)
        target_link_libraries(ll-data PRIVATE ZLIB::ZLIB)
    endif()
    add_executable(ll-bench tools/ll-bench.c)
    target_link_libraries(ll-bench PRIVATE language)
endif()

install(TARGETS language
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/liblanguage DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data")
    install(DIRECTORY data/es data/gl data/it data/da data/sk data/ro data/en data/fr data/ast data/br data/pt data/de data/ca
            DESTINATION ${CMAKE_INSTALL_DATADIR}/liblanguage)
else()
    message(WARNING "data/ not found; run scripts/fetch_data.py to install language data")
endif()
install(FILES bindings/python/liblanguage.py DESTINATION ${CMAKE_INSTALL_DATADIR}/liblanguage/python)
if(LL_BUILD_TOOLS)
    install(TARGETS ll-check ll-conformance ll-data ll-bench RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
configure_file(cmake/liblanguage.pc.in ${CMAKE_CURRENT_BINARY_DIR}/liblanguage.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/liblanguage.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

if(LL_BUILD_TESTS AND NOT LL_USE_XML)
    message(STATUS "LL_USE_XML=OFF: unit/Python tests skipped (they load XML source data)")
endif()
if(LL_BUILD_TESTS AND LL_USE_XML)
    enable_testing()
    add_executable(ll-test-unit tests/test_unit.c)
    target_include_directories(ll-test-unit PRIVATE src)
    target_link_libraries(ll-test-unit PRIVATE language_objects utf8proc PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} Threads::Threads ${CMAKE_DL_LIBS} m)
    if(ZLIB_FOUND)
        target_link_libraries(ll-test-unit PRIVATE ZLIB::ZLIB)
    endif()
    add_test(NAME unit COMMAND ll-test-unit)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND AND LL_BUILD_SHARED)
        add_test(NAME python-bindings
            COMMAND ${Python3_EXECUTABLE} -m unittest discover
                    -s ${CMAKE_CURRENT_SOURCE_DIR}/bindings/python -p "test_*.py" -v)
        set_tests_properties(python-bindings PROPERTIES
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            ENVIRONMENT "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/bindings/python;LIBLANGUAGE_LIBRARY=$<TARGET_FILE:language>;LIBLANGUAGE_DATA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/data")
    endif()
    if(Python3_Interpreter_FOUND AND LL_BUILD_TOOLS)
        add_test(NAME corpus-regression
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_corpus.py
                    --ll-check $<TARGET_FILE:ll-check>
                    --corpus-dir ${CMAKE_CURRENT_SOURCE_DIR}/tests/corpus)
    endif()
endif()

if(LL_BUILD_FUZZERS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LL_BUILD_FUZZERS requires Clang")
    endif()
    add_library(fuzz_objects OBJECT ${LL_SOURCES})
    target_include_directories(fuzz_objects PUBLIC include PRIVATE src)
    target_link_libraries(fuzz_objects
        PUBLIC utf8proc
        PRIVATE PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} Threads::Threads ${CMAKE_DL_LIBS} m
    )
    if(LL_HUNSPELL_INCLUDE)
        target_include_directories(fuzz_objects PRIVATE ${LL_HUNSPELL_INCLUDE})
    endif()
    if(LL_HUNSPELL_LINK)
        target_compile_definitions(fuzz_objects PRIVATE LL_HAVE_HUNSPELL=1)
    endif()
    target_compile_definitions(fuzz_objects PRIVATE
        _GNU_SOURCE
        LL_DEFAULT_DATA_DIR="${LL_DATA_DIR}"
        LL_DEFAULT_DATA_ROOT="${LL_DATA_ROOT}"
    )
    if(LL_USE_XML)
        target_compile_definitions(fuzz_objects PRIVATE LL_USE_XML=1)
    endif()
    if(ZLIB_FOUND)
        target_compile_definitions(fuzz_objects PRIVATE LL_HAVE_ZLIB)
        target_link_libraries(fuzz_objects PRIVATE ZLIB::ZLIB)
    endif()
    target_compile_options(fuzz_objects PRIVATE
        -Wall -Wextra -Wno-unused-parameter
        -fsanitize=fuzzer-no-link,address -fno-omit-frame-pointer -g
    )
    set(FUZZ_TARGETS fuzz_pack fuzz_bundle fuzz_text)
    if(LL_USE_XML)
        list(APPEND FUZZ_TARGETS fuzz_xml)
    endif()
    foreach(fuzz_name ${FUZZ_TARGETS})
        add_executable(${fuzz_name} tests/fuzz/${fuzz_name}.c)
        target_include_directories(${fuzz_name} PRIVATE include src)
        target_link_libraries(${fuzz_name} PRIVATE
            fuzz_objects utf8proc PkgConfig::PCRE2 ${LL_XML_LINK} ${LL_HUNSPELL_LINK} Threads::Threads ${CMAKE_DL_LIBS} m
        )
        if(ZLIB_FOUND)
            target_link_libraries(${fuzz_name} PRIVATE ZLIB::ZLIB)
        endif()
        target_compile_options(${fuzz_name} PRIVATE -fsanitize=fuzzer,address -fno-omit-frame-pointer -g)
        target_link_options(${fuzz_name} PRIVATE -fsanitize=fuzzer,address)
    endforeach()
endif()
