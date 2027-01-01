cmake_minimum_required(VERSION 3.22)

project(kirby LANGUAGES C)

enable_testing()

option(ENABLE_MEMCHECK "Enable AddressSanitizer memory checking" OFF)

# -----------------------------------------------------------------------------
# Options
# -----------------------------------------------------------------------------

option(BUILD_TESTS "Build unit tests" OFF)
option(ENABLE_COVERAGE "Enable coverage reporting" OFF)

# -----------------------------------------------------------------------------
# Compiler configuration
# -----------------------------------------------------------------------------

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# -----------------------------------------------------------------------------
# Version generation
# -----------------------------------------------------------------------------

set(VERSION_TXT ${CMAKE_SOURCE_DIR}/VERSION.txt)

# Generate into build tree
set(GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
set(VERSION_C ${GENERATED_DIR}/version.c)

add_custom_command(
    OUTPUT ${VERSION_C}
    COMMAND bash
        ${CMAKE_SOURCE_DIR}/scripts/generate_version_c.sh
        ${VERSION_C}
        ${VERSION_TXT}
    DEPENDS
        ${VERSION_TXT}
        ${CMAKE_SOURCE_DIR}/scripts/generate_version_c.sh
    COMMENT "Generating version.c"
)

set(STDLIB_KRB ${CMAKE_SOURCE_DIR}/stdlib/stdlib.krb)
set(STDLIB_C ${GENERATED_DIR}/stdlib.c)

add_custom_command(
    OUTPUT ${STDLIB_C}
    COMMAND bash
        ${CMAKE_SOURCE_DIR}/scripts/generate_stdlib_c.sh
        ${STDLIB_C}
        ${STDLIB_KRB}
    DEPENDS
        ${STDLIB_KRB}
        ${CMAKE_SOURCE_DIR}/scripts/generate_stdlib_c.sh
    COMMENT "Generating stdlib.c"
)

file(GLOB HOVER_MARKDOWN CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/docs/hovers/*.md)
set(HOVERS_C ${GENERATED_DIR}/hovers.c)

add_custom_command(
    OUTPUT ${HOVERS_C}
    COMMAND bash
        ${CMAKE_SOURCE_DIR}/scripts/generate_hovers_c.sh
        ${HOVERS_C}
        ${CMAKE_SOURCE_DIR}/docs/hovers
    DEPENDS
        ${HOVER_MARKDOWN}
        ${CMAKE_SOURCE_DIR}/scripts/generate_hovers_c.sh
    COMMENT "Generating hovers.c"
)

# Several targets compile these files. Without one target that makes them first,
# a parallel build writes the same file more than once at the same time.
add_custom_target(generated_sources
    DEPENDS
        ${VERSION_C}
        ${STDLIB_C}
        ${HOVERS_C}
)

# -----------------------------------------------------------------------------
# Shared source list
# -----------------------------------------------------------------------------

set(KIRBY_SOURCES
    src/asserts.c
    src/ast.c
    src/chunk.c
    src/common.c
    src/compile_source.c
    src/compiler.c
    src/debug.c
    src/hashtable.c
    src/lexer.c
    src/modules.c
    src/compiled_unit.c
    src/source_file_set.c
    src/type_info.c
    src/type_info_print.c
    src/span_table.c
    src/definite_assignment.c
    src/gc.c
    src/loader.c
    src/match_check.c
    src/native.c
    src/native_signatures.c
    src/number_kind.c
    src/number_ops.c
    src/object.c
    src/opcode.c
    src/packaged_program.c
    src/parser.c
    src/random.c
    src/scanner.c
    src/strbuf.c
    src/source_error.c
    src/error_position.c
    src/stringset.c
    src/token_stream.c
    src/token.c
    src/top_level.c
    src/typecheck.c
    src/types.c
    src/unit_bytes.c
    src/value.c
    src/vm.c
    ${VERSION_C}
    ${STDLIB_C}
)

# The CLI and the language server both read the project file, load its
# libraries and check a file
set(KIRBY_FRONTEND_SOURCES
    src/check_program.c
    src/file_source.c
    src/project.c
    src/project_files.c
    src/project_modules.c
)

# Only the language server uses these. They are not part of the Kirby libraries.
set(KIRBY_LSP_SOURCES
    src/hover_docs.c
    src/lsp.c
    src/lsp_check_info.c
    src/lsp_check_stdlib.c
    src/lsp_code_action.c
    src/lsp_collect_errors.c
    src/lsp_definition.c
    src/lsp_documents.c
    src/lsp_file_uri.c
    src/lsp_completion.c
    src/lsp_cursor.c
    src/lsp_edit.c
    src/lsp_extract_function.c
    src/lsp_extract_variable.c
    src/lsp_fill_in.c
    src/lsp_hover.c
    src/lsp_indent.c
    src/lsp_module_name.c
    src/lsp_names.c
    src/lsp_outline.c
    src/lsp_overlay.c
    src/lsp_references.c
    src/lsp_rename.c
    src/lsp_selection.c
    src/lsp_signature.c
    src/lsp_stdlib_cache.c
    src/lsp_text_range.c
    src/lsp_type_text.c
    lib/cjson/cJSON.c
    ${HOVERS_C}
)

set(KIRBY_CLI_SOURCES
    src/main.c
    ${KIRBY_FRONTEND_SOURCES}
    ${KIRBY_LSP_SOURCES}
)

# -----------------------------------------------------------------------------
# readline
# -----------------------------------------------------------------------------

# The REPL uses GNU readline. macOS ships libedit in its place, which shows no
# prompt and no echo when input is piped, so Homebrew's readline is preferred
# there. It is keg-only, so it is not on the default search paths. A prefix
# given with -DCMAKE_PREFIX_PATH is searched first.
if(APPLE)
    find_program(BREW_EXECUTABLE brew)

    if(BREW_EXECUTABLE)
        execute_process(
            COMMAND ${BREW_EXECUTABLE} --prefix readline
            OUTPUT_VARIABLE BREW_READLINE_PREFIX
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )

        if(BREW_READLINE_PREFIX)
            list(APPEND CMAKE_PREFIX_PATH ${BREW_READLINE_PREFIX})
        endif()
    endif()
endif()

find_library(READLINE_LIBRARY NAMES readline)
find_path(READLINE_INCLUDE_DIR NAMES readline/readline.h)

if(NOT READLINE_LIBRARY OR NOT READLINE_INCLUDE_DIR)
    message(FATAL_ERROR
        "readline was not found. Install it (libreadline-dev, or "
        "`brew install readline`) or point CMAKE_PREFIX_PATH at it.")
endif()

message(STATUS "readline: ${READLINE_LIBRARY}")

if(APPLE AND READLINE_LIBRARY MATCHES "^(/usr/lib|.*\\.sdk/usr/lib)")
    message(WARNING
        "Using the system readline, which is libedit. It shows no prompt or "
        "echo for piped input, so the REPL test fails. Run `brew install "
        "readline`.")
endif()

# -----------------------------------------------------------------------------
# Shared configuration helpers
# -----------------------------------------------------------------------------

function(configure_kirby_target TARGET_NAME)

    add_dependencies(${TARGET_NAME} generated_sources)

    target_include_directories(${TARGET_NAME}
        PUBLIC
            ${CMAKE_SOURCE_DIR}/src
            ${GENERATED_DIR}
    )

    # BEFORE, so Homebrew's headers are used and not the SDK's libedit ones.
    target_include_directories(${TARGET_NAME} BEFORE
        PUBLIC
            ${READLINE_INCLUDE_DIR}
    )

    target_compile_options(${TARGET_NAME}
        PRIVATE
            -Wall
            -Wextra
            -Wpedantic
    )

    target_link_libraries(${TARGET_NAME}
        PUBLIC
            ${READLINE_LIBRARY}
            m
    )

endfunction()

function(enable_coverage TARGET_NAME)

    if(ENABLE_COVERAGE)

        target_compile_options(${TARGET_NAME}
            PRIVATE
                --coverage
                -O0
                -g
        )

        target_link_options(${TARGET_NAME}
            PRIVATE
                --coverage
        )

    endif()

endfunction()

# -----------------------------------------------------------------------------
# Main runtime library (static)
# -----------------------------------------------------------------------------

add_library(kirby_core STATIC
    ${KIRBY_SOURCES}
)

target_compile_definitions(kirby_core
    PRIVATE
        # DEBUG_TRACE_EXECUTION
)


configure_kirby_target(kirby_core)
enable_coverage(kirby_core)

# -----------------------------------------------------------------------------
# Shared runtime library
# -----------------------------------------------------------------------------

add_library(kirbylib SHARED
    ${KIRBY_SOURCES}
)

set_target_properties(kirbylib PROPERTIES
    OUTPUT_NAME kirby
)

configure_kirby_target(kirbylib)
enable_coverage(kirbylib)

# -----------------------------------------------------------------------------
# Runtime-only library (static)
#
# The VM, garbage collector and natives, without the parser, type checker or
# compiler.
# -----------------------------------------------------------------------------

set(KIRBY_RUNTIME_SOURCES
    src/asserts.c
    src/chunk.c
    src/common.c
    src/compiled_unit.c
    src/span_table.c
    src/gc.c
    src/hashtable.c
    src/loader.c
    src/native.c
    src/number_kind.c
    src/number_ops.c
    src/object.c
    src/packaged_program.c
    src/random.c
    src/stringset.c
    src/strbuf.c
    src/source_error.c
    src/source_file_set.c
    src/error_position.c
    src/unit_bytes.c
    src/value.c
    src/vm.c
    ${VERSION_C}
)

add_library(kirby_runtime STATIC
    ${KIRBY_RUNTIME_SOURCES}
)

configure_kirby_target(kirby_runtime)
enable_coverage(kirby_runtime)

# -----------------------------------------------------------------------------
# Debug runtime library
# -----------------------------------------------------------------------------

add_library(kirby_core_debug STATIC
    ${KIRBY_SOURCES}
)

target_compile_definitions(kirby_core_debug
    PRIVATE
        DEBUG_PRINT_CODE
        DEBUG_STRESS_GC
        # DEBUG_TRACE_EXECUTION
)

configure_kirby_target(kirby_core_debug)
enable_coverage(kirby_core_debug)

if(ENABLE_MEMCHECK)
    target_compile_options(kirby_core_debug PUBLIC -fsanitize=address)
    target_link_options(kirby_core_debug PUBLIC -fsanitize=address)
endif()

# -----------------------------------------------------------------------------
# Debug runtime-only library (static)
# -----------------------------------------------------------------------------

add_library(kirby_runtime_debug STATIC
    ${KIRBY_RUNTIME_SOURCES}
    src/debug.c
)

target_compile_definitions(kirby_runtime_debug
    PRIVATE
        DEBUG_PRINT_CODE
        DEBUG_STRESS_GC
)

configure_kirby_target(kirby_runtime_debug)
enable_coverage(kirby_runtime_debug)

if(ENABLE_MEMCHECK)
    target_compile_options(kirby_runtime_debug PUBLIC -fsanitize=address)
    target_link_options(kirby_runtime_debug PUBLIC -fsanitize=address)
endif()

# -----------------------------------------------------------------------------
# Main executable
# -----------------------------------------------------------------------------

add_executable(krb
    ${KIRBY_CLI_SOURCES}
)

target_link_libraries(krb
    PRIVATE
        kirby_core
)

configure_kirby_target(krb)
enable_coverage(krb)

# Optional debug flags
# target_compile_definitions(kirby PRIVATE DEBUG_TRACE_EXECUTION)
# target_compile_definitions(kirby PRIVATE DEBUG_STRESS_GC)
# target_compile_definitions(kirby PRIVATE DEBUG_LOG_GC)

# -----------------------------------------------------------------------------
# Debug executable
# -----------------------------------------------------------------------------

add_executable(kirby-test
    ${KIRBY_CLI_SOURCES}
)

target_link_libraries(kirby-test
    PRIVATE
        kirby_core_debug
)

configure_kirby_target(kirby-test)
enable_coverage(kirby-test)

if(ENABLE_MEMCHECK)
    target_compile_options(kirby-test PUBLIC -fsanitize=address)
    target_link_options(kirby-test PUBLIC -fsanitize=address)
endif()

# -----------------------------------------------------------------------------
# Runtime for packaged programs
#
# `krb build` copies this executable and attaches a compiled program to it.
# -----------------------------------------------------------------------------

add_executable(krb-runtime
    src/runtime.c
)

target_link_libraries(krb-runtime
    PRIVATE
        kirby_runtime
)

configure_kirby_target(krb-runtime)
enable_coverage(krb-runtime)

# -----------------------------------------------------------------------------
# Debug runtime for packaged programs
#
# Prints the same bytecode as kirby-test, so the E2E snapshots also cover a
# packaged program.
# -----------------------------------------------------------------------------

add_executable(kirby-test-runtime
    src/runtime.c
)

target_link_libraries(kirby-test-runtime
    PRIVATE
        kirby_runtime_debug
)

configure_kirby_target(kirby-test-runtime)
enable_coverage(kirby-test-runtime)

if(ENABLE_MEMCHECK)
    target_compile_options(kirby-test-runtime PUBLIC -fsanitize=address)
    target_link_options(kirby-test-runtime PUBLIC -fsanitize=address)
endif()

# -----------------------------------------------------------------------------
# Unit tests
# -----------------------------------------------------------------------------

if(BUILD_TESTS)

    # The tests check with assert(), which NDEBUG removes in release builds.
    add_compile_options(-UNDEBUG)

    # Compiles in the code that only the unit tests use
    target_compile_definitions(kirby_core_debug PUBLIC KIRBY_TEST)

    add_executable(kirby-version-unit-test
        unit/version.c
    )

    target_link_libraries(kirby-version-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-version-unit-test)
    enable_coverage(kirby-version-unit-test)

    add_test(
        NAME kirby-version-unit-test
        COMMAND kirby-version-unit-test
    )

    add_executable(kirby-random-unit-test
        unit/random.c
    )

    target_link_libraries(kirby-random-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-random-unit-test)
    enable_coverage(kirby-random-unit-test)

    add_test(
        NAME kirby-random-unit-test
        COMMAND kirby-random-unit-test
    )

    add_executable(kirby-runtime-link-unit-test
        unit/runtime_link.c
    )

    target_link_libraries(kirby-runtime-link-unit-test
        PRIVATE
            kirby_runtime
    )

    configure_kirby_target(kirby-runtime-link-unit-test)
    enable_coverage(kirby-runtime-link-unit-test)

    add_test(
        NAME kirby-runtime-link-unit-test
        COMMAND kirby-runtime-link-unit-test
    )

    add_executable(kirby-unit-bytes-unit-test
        unit/unit_bytes.c
    )

    target_link_libraries(kirby-unit-bytes-unit-test
        PRIVATE
            kirby_runtime
    )

    configure_kirby_target(kirby-unit-bytes-unit-test)
    enable_coverage(kirby-unit-bytes-unit-test)

    add_test(
        NAME kirby-unit-bytes-unit-test
        COMMAND kirby-unit-bytes-unit-test
    )

    add_executable(kirby-packaged-program-unit-test
        unit/packaged_program.c
    )

    target_link_libraries(kirby-packaged-program-unit-test
        PRIVATE
            kirby_runtime
    )

    configure_kirby_target(kirby-packaged-program-unit-test)
    enable_coverage(kirby-packaged-program-unit-test)

    add_test(
        NAME kirby-packaged-program-unit-test
        COMMAND kirby-packaged-program-unit-test
    )

    add_executable(kirby-number-kind-unit-test
        unit/number_kind.c
    )

    target_link_libraries(kirby-number-kind-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-number-kind-unit-test)
    enable_coverage(kirby-number-kind-unit-test)

    add_test(
        NAME kirby-number-kind-unit-test
        COMMAND kirby-number-kind-unit-test
    )

    add_executable(kirby-number-ops-unit-test
        unit/number_ops.c
    )

    target_link_libraries(kirby-number-ops-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-number-ops-unit-test)
    enable_coverage(kirby-number-ops-unit-test)

    add_test(
        NAME kirby-number-ops-unit-test
        COMMAND kirby-number-ops-unit-test
    )

    add_executable(kirby-token-unit-test
        unit/token.c
    )

    target_link_libraries(kirby-token-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-token-unit-test)
    enable_coverage(kirby-token-unit-test)

    add_test(
        NAME kirby-token-unit-test
        COMMAND kirby-token-unit-test
    )

    add_executable(kirby-stdlib-unit-test
        unit/stdlib.c
    )

    target_link_libraries(kirby-stdlib-unit-test
        PRIVATE
            kirby_core_debug
    )

    target_compile_definitions(kirby-stdlib-unit-test
        PRIVATE
            KIRBY_STDLIB_PATH="${CMAKE_SOURCE_DIR}/stdlib/stdlib.krb"
    )

    configure_kirby_target(kirby-stdlib-unit-test)
    enable_coverage(kirby-stdlib-unit-test)

    add_test(
        NAME kirby-stdlib-unit-test
        COMMAND kirby-stdlib-unit-test
    )

    add_executable(kirby-opcode-unit-test
        unit/opcode.c
    )

    target_link_libraries(kirby-opcode-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-opcode-unit-test)
    enable_coverage(kirby-opcode-unit-test)

    add_test(
        NAME kirby-opcode-unit-test
        COMMAND kirby-opcode-unit-test
    )

    add_executable(kirby-types-unit-test
        unit/types.c
    )

    target_link_libraries(kirby-types-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-types-unit-test)
    enable_coverage(kirby-types-unit-test)

    add_test(
        NAME kirby-types-unit-test
        COMMAND kirby-types-unit-test
    )

    add_executable(kirby-typecheck-unit-test
        unit/typecheck.c
    )

    target_link_libraries(kirby-typecheck-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-typecheck-unit-test)
    enable_coverage(kirby-typecheck-unit-test)

    add_test(
        NAME kirby-typecheck-unit-test
        COMMAND kirby-typecheck-unit-test
    )

    add_executable(kirby-native-signatures-unit-test
        unit/native_signatures.c
    )

    target_link_libraries(kirby-native-signatures-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-native-signatures-unit-test)
    enable_coverage(kirby-native-signatures-unit-test)

    add_test(
        NAME kirby-native-signatures-unit-test
        COMMAND kirby-native-signatures-unit-test
    )

    add_executable(kirby-typecheck-session-unit-test
        unit/typecheck_session.c
    )

    target_link_libraries(kirby-typecheck-session-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-typecheck-session-unit-test)
    enable_coverage(kirby-typecheck-session-unit-test)

    add_test(
        NAME kirby-typecheck-session-unit-test
        COMMAND kirby-typecheck-session-unit-test
    )

    add_executable(kirby-definite-assignment-unit-test
        unit/definite_assignment.c
    )

    target_link_libraries(kirby-definite-assignment-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-definite-assignment-unit-test)
    enable_coverage(kirby-definite-assignment-unit-test)

    add_test(
        NAME kirby-definite-assignment-unit-test
        COMMAND kirby-definite-assignment-unit-test
    )

    add_executable(kirby-match-check-unit-test
        unit/match_check.c
    )

    target_link_libraries(kirby-match-check-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-match-check-unit-test)
    enable_coverage(kirby-match-check-unit-test)

    add_test(
        NAME kirby-match-check-unit-test
        COMMAND kirby-match-check-unit-test
    )

    add_executable(kirby-stringset-unit-test
        unit/stringset.c
    )

    target_link_libraries(kirby-stringset-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-stringset-unit-test)
    enable_coverage(kirby-stringset-unit-test)

    add_test(
        NAME kirby-stringset-unit-test
        COMMAND kirby-stringset-unit-test
    )

    add_executable(kirby-modules-unit-test
        unit/modules.c
    )

    target_link_libraries(kirby-modules-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-modules-unit-test)
    enable_coverage(kirby-modules-unit-test)

    add_test(
        NAME kirby-modules-unit-test
        COMMAND kirby-modules-unit-test
    )

    add_executable(kirby-value-unit-test
        unit/value.c
    )

    target_link_libraries(kirby-value-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-value-unit-test)
    enable_coverage(kirby-value-unit-test)

    add_test(
        NAME kirby-value-unit-test
        COMMAND kirby-value-unit-test
    )

    add_executable(kirby-parser-unit-test
        unit/parser.c
    )

    target_link_libraries(kirby-parser-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-parser-unit-test)
    enable_coverage(kirby-parser-unit-test)

    add_test(
        NAME kirby-parser-unit-test
        COMMAND kirby-parser-unit-test
    )

    # It reads programs by paths relative to a folder of the source tree
    set_tests_properties(kirby-parser-unit-test PROPERTIES
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/unit
    )

    add_executable(kirby-lexer-unit-test
        unit/lexer.c
    )

    target_link_libraries(kirby-lexer-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lexer-unit-test)
    enable_coverage(kirby-lexer-unit-test)

    add_test(
        NAME kirby-lexer-unit-test
        COMMAND kirby-lexer-unit-test
    )

    add_executable(kirby-tooling-data-unit-test
        unit/tooling_data.c
    )

    target_link_libraries(kirby-tooling-data-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-tooling-data-unit-test)
    enable_coverage(kirby-tooling-data-unit-test)

    add_test(
        NAME kirby-tooling-data-unit-test
        COMMAND kirby-tooling-data-unit-test
    )

    add_executable(kirby-error-position-unit-test
        unit/error_position.c
    )

    target_link_libraries(kirby-error-position-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-error-position-unit-test)
    enable_coverage(kirby-error-position-unit-test)

    add_test(
        NAME kirby-error-position-unit-test
        COMMAND kirby-error-position-unit-test
    )

    add_executable(kirby-source-error-unit-test
        unit/source_error.c
    )

    target_link_libraries(kirby-source-error-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-source-error-unit-test)
    enable_coverage(kirby-source-error-unit-test)

    add_test(
        NAME kirby-source-error-unit-test
        COMMAND kirby-source-error-unit-test
    )

    add_executable(kirby-file-source-unit-test
        unit/file_source.c
        src/file_source.c
    )

    target_link_libraries(kirby-file-source-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-file-source-unit-test)
    enable_coverage(kirby-file-source-unit-test)

    add_test(
        NAME kirby-file-source-unit-test
        COMMAND kirby-file-source-unit-test
    )

    add_executable(kirby-project-unit-test
        unit/project.c
        src/project.c
        src/file_source.c
    )

    target_link_libraries(kirby-project-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-project-unit-test)
    enable_coverage(kirby-project-unit-test)

    add_test(
        NAME kirby-project-unit-test
        COMMAND kirby-project-unit-test
    )

    add_executable(kirby-project-files-unit-test
        unit/project_files.c
        src/project_files.c
        src/project.c
        src/file_source.c
    )

    target_link_libraries(kirby-project-files-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-project-files-unit-test)
    enable_coverage(kirby-project-files-unit-test)

    add_test(
        NAME kirby-project-files-unit-test
        COMMAND kirby-project-files-unit-test
    )

    add_executable(kirby-project-modules-unit-test
        unit/project_modules.c
        src/project.c
        src/project_files.c
    src/project_modules.c
        src/file_source.c
    )

    target_link_libraries(kirby-project-modules-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-project-modules-unit-test)
    enable_coverage(kirby-project-modules-unit-test)

    add_test(
        NAME kirby-project-modules-unit-test
        COMMAND kirby-project-modules-unit-test
    )

    add_executable(kirby-check-program-unit-test
        unit/check_program.c
        src/check_program.c
        src/project.c
        src/project_files.c
    src/project_modules.c
        src/file_source.c
    )

    target_link_libraries(kirby-check-program-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-check-program-unit-test)
    enable_coverage(kirby-check-program-unit-test)

    add_test(
        NAME kirby-check-program-unit-test
        COMMAND kirby-check-program-unit-test
    )

    add_executable(kirby-lsp-unit-test
        unit/lsp.c
        ${KIRBY_FRONTEND_SOURCES}
        ${KIRBY_LSP_SOURCES}
    )

    target_link_libraries(kirby-lsp-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-unit-test)
    enable_coverage(kirby-lsp-unit-test)

    add_test(
        NAME kirby-lsp-unit-test
        COMMAND kirby-lsp-unit-test
    )

    add_executable(kirby-lsp-collect-errors-unit-test
        unit/lsp_collect_errors.c
        src/lsp_check_stdlib.c
        src/lsp_collect_errors.c
        src/check_program.c
        src/project.c
        src/project_files.c
    src/project_modules.c
        src/file_source.c
    )

    target_link_libraries(kirby-lsp-collect-errors-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-collect-errors-unit-test)
    enable_coverage(kirby-lsp-collect-errors-unit-test)

    add_test(
        NAME kirby-lsp-collect-errors-unit-test
        COMMAND kirby-lsp-collect-errors-unit-test
    )

    add_executable(kirby-lsp-outline-unit-test
        unit/lsp_outline.c
        src/lsp_outline.c
        src/lsp_text_range.c
        src/project.c
        src/project_files.c
    src/project_modules.c
        src/file_source.c
    )

    target_link_libraries(kirby-lsp-outline-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-outline-unit-test)
    enable_coverage(kirby-lsp-outline-unit-test)

    add_test(
        NAME kirby-lsp-outline-unit-test
        COMMAND kirby-lsp-outline-unit-test
    )

    add_executable(kirby-lsp-completion-unit-test
        unit/lsp_completion.c
        ${KIRBY_FRONTEND_SOURCES}
        ${KIRBY_LSP_SOURCES}
    )

    target_link_libraries(kirby-lsp-completion-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-completion-unit-test)
    enable_coverage(kirby-lsp-completion-unit-test)

    add_test(
        NAME kirby-lsp-completion-unit-test
        COMMAND kirby-lsp-completion-unit-test
    )

    add_executable(kirby-lsp-signature-unit-test
        unit/lsp_signature.c
        ${KIRBY_FRONTEND_SOURCES}
        ${KIRBY_LSP_SOURCES}
    )

    target_link_libraries(kirby-lsp-signature-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-signature-unit-test)
    enable_coverage(kirby-lsp-signature-unit-test)

    add_test(
        NAME kirby-lsp-signature-unit-test
        COMMAND kirby-lsp-signature-unit-test
    )

    add_executable(kirby-lsp-code-action-unit-test
        unit/lsp_code_action.c
        ${KIRBY_FRONTEND_SOURCES}
        ${KIRBY_LSP_SOURCES}
    )

    target_link_libraries(kirby-lsp-code-action-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-code-action-unit-test)
    enable_coverage(kirby-lsp-code-action-unit-test)

    add_test(
        NAME kirby-lsp-code-action-unit-test
        COMMAND kirby-lsp-code-action-unit-test
    )

    add_executable(kirby-lsp-text-range-unit-test
        unit/lsp_text_range.c
        src/lsp_text_range.c
    )

    target_link_libraries(kirby-lsp-text-range-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-text-range-unit-test)
    enable_coverage(kirby-lsp-text-range-unit-test)

    add_test(
        NAME kirby-lsp-text-range-unit-test
        COMMAND kirby-lsp-text-range-unit-test
    )

    add_executable(kirby-lsp-documents-unit-test
        unit/lsp_documents.c
        src/lsp_documents.c
        src/lsp_file_uri.c
        src/file_source.c
    )

    target_link_libraries(kirby-lsp-documents-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-documents-unit-test)
    enable_coverage(kirby-lsp-documents-unit-test)

    add_test(
        NAME kirby-lsp-documents-unit-test
        COMMAND kirby-lsp-documents-unit-test
    )

    add_executable(kirby-lsp-file-uri-unit-test
        unit/lsp_file_uri.c
        src/lsp_file_uri.c
    )

    target_link_libraries(kirby-lsp-file-uri-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-file-uri-unit-test)
    enable_coverage(kirby-lsp-file-uri-unit-test)

    add_test(
        NAME kirby-lsp-file-uri-unit-test
        COMMAND kirby-lsp-file-uri-unit-test
    )

    add_executable(kirby-lsp-stdlib-cache-unit-test
        unit/lsp_stdlib_cache.c
        src/lsp_stdlib_cache.c
    )

    target_link_libraries(kirby-lsp-stdlib-cache-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-lsp-stdlib-cache-unit-test)
    enable_coverage(kirby-lsp-stdlib-cache-unit-test)

    add_test(
        NAME kirby-lsp-stdlib-cache-unit-test
        COMMAND kirby-lsp-stdlib-cache-unit-test
    )

    add_executable(kirby-hover-docs-unit-test
        unit/hover_docs.c
        src/hover_docs.c
        ${HOVERS_C}
    )

    target_link_libraries(kirby-hover-docs-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-hover-docs-unit-test)
    enable_coverage(kirby-hover-docs-unit-test)

    add_test(
        NAME kirby-hover-docs-unit-test
        COMMAND kirby-hover-docs-unit-test
    )

    add_executable(kirby-span-table-unit-test
        unit/span_table.c
    )

    target_link_libraries(kirby-span-table-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-span-table-unit-test)
    enable_coverage(kirby-span-table-unit-test)

    add_test(
        NAME kirby-span-table-unit-test
        COMMAND kirby-span-table-unit-test
    )

    add_executable(kirby-file-set-unit-test
        unit/source_file_set.c
    )

    target_link_libraries(kirby-file-set-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-file-set-unit-test)
    enable_coverage(kirby-file-set-unit-test)

    add_test(
        NAME kirby-file-set-unit-test
        COMMAND kirby-file-set-unit-test
    )

    add_executable(kirby-type-info-unit-test
        unit/type_info.c
    )

    target_link_libraries(kirby-type-info-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-type-info-unit-test)
    enable_coverage(kirby-type-info-unit-test)

    add_test(
        NAME kirby-type-info-unit-test
        COMMAND kirby-type-info-unit-test
    )

    add_executable(kirby-type-members-unit-test
        unit/type_members.c
    )

    target_link_libraries(kirby-type-members-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-type-members-unit-test)
    enable_coverage(kirby-type-members-unit-test)

    add_test(
        NAME kirby-type-members-unit-test
        COMMAND kirby-type-members-unit-test
    )

    add_executable(kirby-spans-unit-test
        unit/spans.c
    )

    target_link_libraries(kirby-spans-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-spans-unit-test)
    enable_coverage(kirby-spans-unit-test)

    add_test(
        NAME kirby-spans-unit-test
        COMMAND kirby-spans-unit-test
    )

    add_executable(kirby-vm-field-limit-unit-test
        unit/vm_field_limit.c
    )

    target_link_libraries(kirby-vm-field-limit-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-vm-field-limit-unit-test)
    enable_coverage(kirby-vm-field-limit-unit-test)

    add_test(
        NAME kirby-vm-field-limit-unit-test
        COMMAND kirby-vm-field-limit-unit-test
    )

    add_executable(kirby-vm-invoke-unit-test
        unit/vm_invoke.c
    )

    target_link_libraries(kirby-vm-invoke-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-vm-invoke-unit-test)
    enable_coverage(kirby-vm-invoke-unit-test)

    add_test(
        NAME kirby-vm-invoke-unit-test
        COMMAND kirby-vm-invoke-unit-test
    )

    add_executable(kirby-vm-enum-unit-test
        unit/vm_enum.c
    )

    target_link_libraries(kirby-vm-enum-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-vm-enum-unit-test)
    enable_coverage(kirby-vm-enum-unit-test)

    add_test(
        NAME kirby-vm-enum-unit-test
        COMMAND kirby-vm-enum-unit-test
    )

    add_executable(kirby-native-files-unit-test
        unit/native_files.c
    )

    target_link_libraries(kirby-native-files-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-native-files-unit-test)
    enable_coverage(kirby-native-files-unit-test)

    add_test(
        NAME kirby-native-files-unit-test
        COMMAND kirby-native-files-unit-test
    )

    add_executable(kirby-vm-interpret-main-unit-test
        unit/vm_interpret_main.c
    )

    target_link_libraries(kirby-vm-interpret-main-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-vm-interpret-main-unit-test)
    enable_coverage(kirby-vm-interpret-main-unit-test)

    add_test(
        NAME kirby-vm-interpret-main-unit-test
        COMMAND kirby-vm-interpret-main-unit-test
    )

    add_executable(kirby-primitive-methods-unit-test
        unit/primitive_methods.c
    )

    target_link_libraries(kirby-primitive-methods-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-primitive-methods-unit-test)
    enable_coverage(kirby-primitive-methods-unit-test)

    add_test(
        NAME kirby-primitive-methods-unit-test
        COMMAND kirby-primitive-methods-unit-test
    )

    add_executable(kirby-vm-repl-immutability-unit-test
        unit/vm_repl_immutability.c
    )

    target_link_libraries(kirby-vm-repl-immutability-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-vm-repl-immutability-unit-test)
    enable_coverage(kirby-vm-repl-immutability-unit-test)

    add_test(
        NAME kirby-vm-repl-immutability-unit-test
        COMMAND kirby-vm-repl-immutability-unit-test
    )

    add_executable(kirby-compiler-string-conversion-unit-test
        unit/compiler_string_conversion.c
    )

    target_link_libraries(kirby-compiler-string-conversion-unit-test
        PRIVATE
            kirby_core_debug
    )

    configure_kirby_target(kirby-compiler-string-conversion-unit-test)
    enable_coverage(kirby-compiler-string-conversion-unit-test)

    add_test(
        NAME kirby-compiler-string-conversion-unit-test
        COMMAND kirby-compiler-string-conversion-unit-test
    )
endif()
